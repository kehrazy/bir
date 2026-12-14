//===- Parser.cpp - Generic expression assembly ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "Parser.h"
#include "AsmParserImpl.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Diagnostics.h"
#include "bir/IR/Verifier.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/SaveAndRestore.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
using namespace bir::detail;
using llvm::function_ref;

ParserConfig::ParserConfig(BIRContext *context) : context(context) {
  DialectRegistry builtins;
  builtins.addOperations<
#define GET_OP_LIST
#include "bir/IR/BuiltinOps.cpp.inc"
      >();
  for (auto init : builtins.operations)
    addOperation(init(context));
}

ParserConfig::ParserConfig(BIRContext *context, const DialectRegistry &registry)
    : ParserConfig(context) {
  this->registry = &registry;
  for (auto init : registry.operations)
    addOperation(init(context));
  for (const auto &create : registry.architectures)
    architectures.push_back(create(context));
}

Value ParserConfig::lookupInput(StringRef name) const {
  for (auto *arch : architectures)
    if (Value value = arch->lookupInput(name))
      return value;
  return {};
}

void ParserConfig::addOperation(InstructionName name) {
  if (auto *syntax = name.getInterface<OpAsmOpInterface>())
    if (!syntax->getAsmOperator().empty())
      infixOperators.try_emplace(syntax->getAsmOperator(), name);
}

ParseResult
Parser::parseCommaSeparatedList(function_ref<ParseResult()> parseElementFn) {
  // Non-empty case starts with an element.
  if (parseElementFn())
    return failure();

  // Otherwise we have a list of comma separated elements.
  while (consumeIf(Token::comma)) {
    if (parseElementFn())
      return failure();
  }
  return success();
}

/// Parse a comma-separated list of elements, terminated with an arbitrary
/// token.  This allows empty lists if allowEmptyList is true.
///
///   abstract-list ::= rightToken                  // if allowEmptyList == true
///   abstract-list ::= element (',' element)* rightToken
///
ParseResult
Parser::parseCommaSeparatedListUntil(Token::Kind rightToken,
                                     function_ref<ParseResult()> parseElement,
                                     bool allowEmptyList) {
  // Handle the empty case.
  if (getToken().is(rightToken)) {
    if (!allowEmptyList)
      return emitWrongTokenError("expected list element");
    consumeToken(rightToken);
    return success();
  }

  if (parseCommaSeparatedList(parseElement) ||
      parseToken(rightToken, "expected ',' or '" +
                                 Token::getTokenSpelling(rightToken) + "'"))
    return failure();

  return success();
}

InFlightDiagnostic Parser::emitError(const Twine &message) {
  auto loc = state.curToken.getLoc();
  if (state.curToken.isNot(Token::eof) ||
      loc.getPointer() == state.lex.getBufferBegin())
    return emitError(loc, message);

  // If the error is to be emitted at EOF, move it back one character.
  return emitError(SMLoc::getFromPointer(loc.getPointer() - 1), message);
}

/// Find the start of a line comment (`//`) in the given string, ignoring
/// occurrences inside string literals. Returns StringRef::npos if no comment
/// is found.
static size_t findCommentStart(StringRef line) {
  // Fast path: no comment in line at all.
  size_t slashPos = line.find("//");
  if (slashPos == StringRef::npos)
    return StringRef::npos;

  // Fast path: comment at start of line, or no quote before the '//'.
  if (slashPos == 0)
    return 0;
  size_t quotePos = line.find('"');
  if (quotePos == StringRef::npos || quotePos > slashPos)
    return slashPos;

  // A quote appears before '//'. Parse carefully to handle string literals.
  bool inString = false;
  for (size_t i = 0, e = line.size(); i < e; ++i) {
    char c = line[i];
    if (inString) {
      // Skip escaped characters inside strings.
      if (c == '\\') {
        ++i;
        continue;
      }
      if (c == '"')
        inString = false;
    } else {
      if (c == '"') {
        inString = true;
      } else if (c == '/' && i + 1 < e && line[i + 1] == '/') {
        return i;
      }
    }
  }
  return StringRef::npos;
}

InFlightDiagnostic Parser::emitError(SMLoc loc, const Twine &message) {
  auto diag = bir::emitError(getEncodedSourceLocation(loc), message);

  // If we hit a parse error in response to a lexer error, then the lexer
  // already reported the error.
  if (getToken().is(Token::error))
    diag.abandon();
  return diag;
}

/// Emit an error about a "wrong token".  If the current token is at the
/// start of a source line, this will apply heuristics to back up and report
/// the error at the end of the previous line, which is where the expected
/// token is supposed to be.
InFlightDiagnostic Parser::emitWrongTokenError(const Twine &message) {
  auto loc = state.curToken.getLoc();

  // If the error is to be emitted at EOF, move it back one character.
  if (state.curToken.is(Token::eof) &&
      loc.getPointer() != state.lex.getBufferBegin())
    loc = SMLoc::getFromPointer(loc.getPointer() - 1);

  // This is the location we were originally asked to report the error at.
  auto originalLoc = loc;

  // Determine if the token is at the start of the current line.
  const char *bufferStart = state.lex.getBufferBegin();
  const char *curPtr = loc.getPointer();

  // Use this StringRef to keep track of what we are going to back up through,
  // it provides nicer string search functions etc.
  StringRef startOfBuffer(bufferStart, curPtr - bufferStart);

  // Back up over entirely blank lines.
  while (true) {
    // Back up until we see a \n, but don't look past the buffer start.
    startOfBuffer = startOfBuffer.rtrim(" \t");

    // For tokens with no preceding source line, just emit at the original
    // location.
    if (startOfBuffer.empty())
      return emitError(originalLoc, message);

    // If we found something that isn't the end of line, then we're done.
    if (startOfBuffer.back() != '\n' && startOfBuffer.back() != '\r')
      return emitError(SMLoc::getFromPointer(startOfBuffer.end()), message);

    // Drop the \n so we emit the diagnostic at the end of the line.
    startOfBuffer = startOfBuffer.drop_back();

    // Check to see if the preceding line has a comment on it.
    auto prevLine = startOfBuffer;
    size_t newLineIndex = prevLine.find_last_of("\n\r");
    if (newLineIndex != StringRef::npos)
      prevLine = prevLine.drop_front(newLineIndex);

    // If we find a // in the current line (outside of string literals), then
    // emit the diagnostic before it.
    size_t commentStart = findCommentStart(prevLine);
    if (commentStart != StringRef::npos)
      startOfBuffer = startOfBuffer.drop_back(prevLine.size() - commentStart);
  }
}

/// Consume the specified token if present and return success.  On failure,
/// output a diagnostic and return failure.
ParseResult Parser::parseToken(Token::Kind expectedToken,
                               const Twine &message) {
  if (consumeIf(expectedToken))
    return success();
  return emitWrongTokenError(message);
}

/// Parses a quoted string token if present.
ParseResult Parser::parseOptionalString(std::string *string) {
  if (getToken().isNot(Token::string))
    return failure();

  if (string)
    *string = getToken().getStringValue();
  consumeToken();
  return success();
}

ParseResult Parser::parseOptionalKeyword(StringRef *keyword) {
  // Check that the current token is a keyword.
  if (!isCurrentTokenAKeyword())
    return failure();

  *keyword = getTokenSpelling();
  consumeToken();
  return success();
}

ParseResult Parser::parseOptionalKeywordOrString(std::string *result) {
  StringRef keyword;
  if (succeeded(parseOptionalKeyword(&keyword))) {
    *result = keyword.str();
    return success();
  }

  return parseOptionalString(result);
}

ParseResult Parser::parseName(std::string &name) {
  if (parseOptionalKeywordOrString(&name))
    return emitError("expected identifier or string");
  return success();
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

ParseResult Parser::parseIntegerInDimensionList(int64_t &value) {
  // Hexadecimal integer literals (starting with `0x`) are not allowed in
  // aggregate type declarations.  Therefore, `0xf32` should be processed as
  // a sequence of separate elements `0`, `x`, `f32`.
  if (getTokenSpelling().size() > 1 && getTokenSpelling()[1] == 'x') {
    // We can get here only if the token is an integer literal.  Hexadecimal
    // integer literals can only start with `0x` (`1x` wouldn't lex as a
    // literal, just `1` would, at which point we don't get into this
    // branch).
    assert(getTokenSpelling()[0] == '0' && "invalid integer literal");
    value = 0;
    state.lex.resetPointer(getTokenSpelling().data() + 1);
    consumeToken();
  } else {
    // Make sure this integer value is in bound and valid.
    std::optional<uint64_t> dimension = getToken().getUInt64IntegerValue();
    if (!dimension ||
        *dimension > (uint64_t)std::numeric_limits<int64_t>::max())
      return emitError("invalid dimension");
    value = (int64_t)*dimension;
    consumeToken(Token::integer);
  }
  return success();
}

/// Parse an 'x' token in a dimension list, handling the case where the x is
/// juxtaposed with an element type, as in "xf32", leaving the "f32" as the next
/// token.
ParseResult Parser::parseXInDimensionList() {
  if (getToken().isNot(Token::bare_identifier) || getTokenSpelling()[0] != 'x')
    return emitWrongTokenError("expected 'x' in dimension list");

  // If we had a prefix of 'x', lex the next token immediately after the 'x'.
  if (getTokenSpelling().size() != 1)
    state.lex.resetPointer(getTokenSpelling().data() + 1);

  // Consume the 'x'.
  consumeToken(Token::bare_identifier);

  return success();
}

ParseResult Parser::parseVectorType(Type &type) {
  if (failed(parseToken(Token::less, "expected '<'")))
    return failure();
  SmallVector<int64_t> shape;
  Type element;
  do {
    int64_t size = -1;
    if (consumeIf(Token::question)) {
      if (!getTokenSpelling().starts_with("x") && !shape.empty()) {
        element = NoneType::get(context);
        break;
      }
    } else {
      if (getToken().is(Token::integer) && parseIntegerInDimensionList(size))
        return failure();
      if (size <= 0)
        return emitError("expected a positive vector dimension or '?'");
    }
    shape.push_back(size);
    if (parseXInDimensionList())
      return failure();
  } while (getToken().isAny(Token::integer, Token::question));

  if (!element && failed(parseType(element)))
    return failure();
  if (!isa<IntegerType, FloatType, NoneType>(element))
    return emitError("expected a numeric vector element type or '?'");
  if (failed(parseToken(Token::greater, "expected '>'")))
    return failure();
  type = VectorType::get(shape, element);
  return success();
}

ParseResult Parser::parseType(Type &type) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (getToken().is(Token::exclamation_identifier)) {
    SMLoc nameLoc = getToken().getLoc();
    StringRef name = getTokenSpelling().drop_front();
    consumeToken();
    auto parse = config.getRegistry()
                     ? config.getRegistry()->getTypeParser(name)
                     : nullptr;
    if (!parse)
      return emitError(nameLoc, "unknown type '!") << name << "'";
    AsmParserImpl<AsmParser> asmParser(nameLoc, *this);
    type = parse(asmParser);
    return success(bool(type));
  }
  if (consumeIf(Token::kw_none)) {
    type = NoneType::get(context);
    return success();
  }
  if (consumeIf(Token::kw_vector))
    return parseVectorType(type);
  if (consumeIf(Token::kw_ref)) {
    Type element;
    if (failed(parseToken(Token::less, "expected '<'")) ||
        failed(parseType(element)) ||
        failed(parseToken(Token::greater, "expected '>'")))
      return failure();
    type = RefType::get(element);
    return success();
  }

  if (getToken().is(Token::inttype)) {
    auto width = getToken().getIntTypeBitwidth();
    if (!width || !*width || getToken().getIntTypeSignedness())
      return emitError("expected a positive bit width");
    if (*width >= 1u << 24)
      return emitError("integer width exceeds 16777215 bits");
    type = IntegerType::get(context, *width);
  } else if (getToken().isAny(Token::kw_f16, Token::kw_f32, Token::kw_f64)) {
    unsigned width = getToken().is(Token::kw_f16)   ? 16
                     : getToken().is(Token::kw_f32) ? 32
                                                    : 64;
    type = FloatType::get(context, width);
  } else {
    return emitError("expected type");
  }
  consumeToken();
  return success();
}

Type bir::parseType(StringRef text, const ParserConfig &config) {
  llvm::SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(
      llvm::MemoryBuffer::getMemBuffer(text, "<string>",
                                       /*RequiresNullTerminator=*/false),
      SMLoc());
  ParserState state(sourceMgr, config);
  Parser parser(state);
  Type type;
  if (failed(parser.parseType(type)) || failed(parser.parseEnd()))
    return {};
  return type;
}

//===----------------------------------------------------------------------===//
// Attributes
//===----------------------------------------------------------------------===//

ParseResult Parser::parseFloatFromLiteral(std::optional<APFloat> &result,
                                          const Token &tok, bool isNegative,
                                          const llvm::fltSemantics &semantics) {
  // Check for a floating point value.
  if (tok.is(Token::floatliteral)) {
    // Parse with the requested semantics directly. Going through a double
    // first would lose range and precision for wider semantics, such as f80.
    APFloat value(semantics);
    auto status = value.convertFromString(tok.getSpelling(),
                                          APFloat::rmNearestTiesToEven);
    if (!status)
      return emitError(tok.getLoc(), llvm::toString(status.takeError()));
    if (*status & APFloat::opOverflow)
      return emitError(tok.getLoc(), "floating-point literal out of range");

    if (isNegative)
      value.changeSign();
    result.emplace(std::move(value));
    return success();
  }

  // Check for a hexadecimal float value.
  if (tok.is(Token::integer))
    return parseFloatFromIntegerLiteral(result, tok, isNegative, semantics);

  return emitError(tok.getLoc()) << "expected floating point literal";
}

/// Parse a floating point value from an integer literal token.
ParseResult
Parser::parseFloatFromIntegerLiteral(std::optional<APFloat> &result,
                                     const Token &tok, bool isNegative,
                                     const llvm::fltSemantics &semantics) {
  StringRef spelling = tok.getSpelling();
  bool isHex = spelling.size() > 1 && spelling[1] == 'x';
  if (!isHex) {
    return emitError(tok.getLoc(), "unexpected decimal integer literal for a "
                                   "floating point value")
               .attachNote()
           << "add a trailing dot to make the literal a float";
  }
  if (isNegative) {
    return emitError(tok.getLoc(),
                     "hexadecimal float literal should not have a "
                     "leading minus");
  }

  APInt intValue;
  tok.getSpelling().getAsInteger(isHex ? 0 : 10, intValue);
  auto typeSizeInBits = APFloat::semanticsSizeInBits(semantics);
  if (intValue.getActiveBits() > typeSizeInBits) {
    return emitError(tok.getLoc(),
                     "hexadecimal float constant out of range for type");
  }

  APInt truncatedValue(typeSizeInBits,
                       ArrayRef(intValue.getRawData(), intValue.getNumWords()));
  result.emplace(semantics, truncatedValue);
  return success();
}

/// Construct an APInt from a parsed value, a known attribute type and
/// sign.
static std::optional<APInt>
buildAttributeAPInt(IntegerType type, bool isNegative, StringRef spelling) {
  // Parse the integer value into an APInt that is big enough to hold the value.
  APInt result;
  bool isHex = spelling.size() > 1 && spelling[1] == 'x';
  if (spelling.getAsInteger(isHex ? 0 : 10, result))
    return std::nullopt;

  // Extend or truncate the bitwidth to the right size.
  unsigned width = type.getWidth();

  if (width > result.getBitWidth()) {
    result = result.zext(width);
  } else if (width < result.getBitWidth()) {
    // The parser can return an unnecessarily wide result with leading zeros.
    // This isn't a problem, but truncating off bits is bad.
    if (result.countl_zero() < result.getBitWidth() - width)
      return std::nullopt;

    result = result.trunc(width);
  }

  if (isNegative) {
    // The value is negative, we have an overflow if the sign bit is not set
    // in the negated apInt.
    result.negate();
    if (!result.isSignBitSet())
      return std::nullopt;
  }

  return result;
}

/// Parse a decimal or a hexadecimal literal, which can be either an integer
/// or a float attribute.
ParseResult Parser::parseNumber(Attribute &attr, Type type, Type *resultType) {
  SMLoc start = getToken().getLoc();
  bool negative = consumeIf(Token::minus);
  if (getToken().isNot(Token::integer, Token::floatliteral))
    return emitError("expected numeric literal");
  Token tok = getToken();
  consumeToken();
  if (consumeIf(Token::colon)) {
    if (failed(parseType(type)))
      return failure();
  } else if (!type) {
    return emitError("expected a type for the literal");
  }

  if (resultType) {
    *resultType = type;
    type = getLiteralType(type);
  }
  if (auto integer = dyn_cast<IntegerType>(type)) {
    if (tok.isNot(Token::integer))
      return emitError(start, "expected integer literal");
    auto bits = buildAttributeAPInt(integer, negative, tok.getSpelling());
    if (!bits)
      return emitError(start, "integer literal out of range for ") << type;
    attr = IntegerAttr::get(integer, *bits);
    return success();
  }

  auto fp = dyn_cast<FloatType>(type);
  if (!fp)
    return emitError(start, "expected an integer or floating-point type");
  std::optional<APFloat> result;
  if (parseFloatFromLiteral(result, tok, negative, fp.getFloatSemantics()))
    return failure();
  attr = FloatAttr::get(fp, *result);
  return success();
}

ParseResult Parser::parseDictionary(DictionaryAttr &dict) {
  if (failed(parseToken(Token::l_brace, "expected '{'")))
    return failure();
  NamedAttrList attrs;
  auto parseEntry = [&]() -> LogicalResult {
    std::string name;
    Attribute value;
    if (failed(parseName(name)) ||
        failed(parseToken(Token::equal, "expected '='")) ||
        failed(parseAttribute(value)))
      return failure();
    if (name.empty())
      return emitError("expected non-empty attribute name");
    attrs.append(name, value);
    return success();
  };
  if (failed(parseCommaSeparatedListUntil(Token::r_brace, parseEntry)))
    return failure();
  if (auto dup = attrs.findDuplicate())
    return emitError("duplicate attribute '")
           << dup->getName().getValue() << "'";
  dict = attrs.getDictionary(context);
  return success();
}

ParseResult Parser::parseArray(Attribute &attr) {
  if (failed(parseToken(Token::less, "expected '<'")) ||
      parseToken(Token::inttype, "expected 'i64'"))
    return failure();
  if (getLastToken().getSpelling() != "i64")
    return emitError(getLastToken().getLoc(), "expected 'i64'");
  SmallVector<int64_t> values;
  if (consumeIf(Token::colon)) {
    do {
      bool negative = consumeIf(Token::minus);
      if (getToken().isNot(Token::integer))
        return emitError("expected a signed 64-bit integer");
      auto value = getToken().getUInt64IntegerValue();
      if (!value || *value > uint64_t(INT64_MAX) + negative)
        return emitError("expected a signed 64-bit integer");
      consumeToken();
      values.push_back(negative ? -*value : *value);
    } while (consumeIf(Token::comma));
  }
  if (failed(parseToken(Token::greater, "expected '>'")))
    return failure();
  attr = DenseI64ArrayAttr::get(context, values);
  return success();
}

ParseResult Parser::parseUInt64(uint64_t &value) {
  if (getToken().isNot(Token::integer))
    return emitError("expected an unsigned 64-bit integer");
  auto integer = getToken().getUInt64IntegerValue();
  if (!integer)
    return emitError("expected an unsigned 64-bit integer");
  value = *integer;
  consumeToken();
  return success();
}

ParseResult Parser::parseLocation(Attribute &attr) {
  if (failed(parseToken(Token::kw_loc, "expected 'loc'")) ||
      failed(parseToken(Token::l_paren, "expected '('")))
    return failure();
  if (getToken().is(Token::hash_identifier)) {
    if (failed(parseAttribute(attr)))
      return failure();
    if (!isa<LocationAttr>(attr))
      return emitError("expected a location attribute");
    return parseToken(Token::r_paren, "expected ')'");
  }
  if (consumeIf(Token::kw_unknown)) {
    attr = UnknownLoc::get(context);
    return parseToken(Token::r_paren, "expected ')'");
  }
  if (failed(parseToken(Token::kw_bytes, "expected 'bytes'")) ||
      failed(parseToken(Token::less, "expected '<'")))
    return failure();

  // An untyped number starts the range. A typed literal is a view attribute.
  uint64_t offset, length;
  Attribute rangeView;
  bool hasOffset = false;
  if (getToken().is(Token::integer)) {
    SMLoc start = getToken().getLoc();
    consumeToken();
    hasOffset = getToken().is(Token::comma);
    resetToken(start.getPointer());
  }
  if (hasOffset) {
    if (parseUInt64(offset))
      return failure();
  } else {
    if (failed(parseAttribute(rangeView)) ||
        failed(parseToken(Token::comma, "expected ','")) ||
        failed(parseUInt64(offset)))
      return failure();
  }
  if (failed(parseToken(Token::comma, "expected ','")) ||
      failed(parseUInt64(length)) ||
      failed(parseToken(Token::greater, "expected '>'")) ||
      failed(parseToken(Token::r_paren, "expected ')'")))
    return failure();
  attr = ByteRangeLoc::get(context, offset, length, rangeView);
  return success();
}

ParseResult Parser::parseAttribute(Attribute &attr) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (getToken().is(Token::string)) {
    std::string value = getToken().getStringValue();
    consumeToken();
    Type type = NoneType::get(context);
    if (consumeIf(Token::colon) && failed(parseType(type)))
      return failure();
    attr = StringAttr::get(value, type);
    return success();
  }
  if (getToken().is(Token::l_brace)) {
    DictionaryAttr dict;
    if (failed(parseDictionary(dict)))
      return failure();
    attr = dict;
    return success();
  }
  if (getToken().is(Token::hash_identifier)) {
    SMLoc nameLoc = getToken().getLoc();
    StringRef name = getTokenSpelling().drop_front();
    consumeToken();
    auto parse = config.getRegistry()
                     ? config.getRegistry()->getAttributeParser(name)
                     : nullptr;
    if (!parse)
      return emitError(nameLoc, "unknown attribute '#") << name << "'";
    AsmParserImpl<AsmParser> asmParser(nameLoc, *this);
    attr = parse(asmParser);
    return success(bool(attr));
  }
  if (getToken().is(Token::kw_loc))
    return parseLocation(attr);
  if (consumeIf(Token::kw_array))
    return parseArray(attr);
  return parseNumber(attr);
}

Attribute bir::parseAttribute(StringRef text, const ParserConfig &config) {
  llvm::SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(
      llvm::MemoryBuffer::getMemBuffer(text, "<string>",
                                       /*RequiresNullTerminator=*/false),
      SMLoc());
  ParserState state(sourceMgr, config);
  Parser parser(state);
  Attribute attr;
  if (failed(parser.parseAttribute(attr)) || failed(parser.parseEnd()))
    return {};
  return attr;
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

ParseResult
Parser::parseFunctionResultTypes(llvm::SmallVectorImpl<Type> &elements) {
  if (getToken().is(Token::l_paren))
    return parseTypeListParens(elements);

  return parseType(elements.emplace_back());
}

ParseResult Parser::parseTypeListParens(llvm::SmallVectorImpl<Type> &types) {
  if (failed(parseToken(Token::l_paren, "expected '('")))
    return failure();
  return parseCommaSeparatedListUntil(
      Token::r_paren, [&] { return parseType(types.emplace_back()); });
}

ParseResult Parser::parseOperand(Block &block, Operand &operand) {
  operand.start = getToken().getLoc();
  bool quoted = getToken().is(Token::string);
  if (failed(parseName(operand.name)))
    return failure();
  if (!quoted || getToken().isNot(Token::l_paren))
    return success();

  Instruction *owner;
  if (failed(parseOperation(block, operand.start, operand.name, owner)))
    return failure();
  return parseResult(owner, operand.start, operand.value);
}

ParseResult Parser::parseResult(Instruction *owner, SMLoc start,
                                Value &result) {
  if (owner->getNumResults() > 1 && parseSuffix(owner))
    return failure();

  unsigned index = 0;
  if (getToken().is(Token::hash_identifier)) {
    auto number = getToken().getHashIdentifierNumber();
    if (!number)
      return emitError("expected result number");
    index = *number;
    consumeToken();
  } else if (owner->getNumResults() > 1) {
    return emitError("expected '#<index>' to select a result");
  }
  if (index >= owner->getNumResults())
    return bir::emitError(getEncodedSourceLocation(start))
           << "result #" << index << " out of range for '" << owner->getName()
           << "'";
  result = owner->getResult(index);
  return success();
}

ParseResult Parser::resolveOperands(InstructionState &state,
                                    ArrayRef<Operand> operands) {
  SmallVector<Type> types;
  if (failed(parseTypeListParens(types)))
    return failure();
  if (types.size() != operands.size())
    return bir::emitError(state.location)
           << "expected " << operands.size() << " operand types, got "
           << types.size();

  // Every occurrence of an operation has been built independently. Only the
  // inputs need the enclosing signature to determine their types.
  for (auto [operand, type] : llvm::zip_equal(operands, types)) {
    Value value = operand.value;
    if (!value) {
      Value &input = inputs[operand.name];
      if (!input)
        input = config.lookupInput(operand.name);
      if (!input)
        input = Value::createInput(operand.name, type);
      value = input;
    }
    if (value.getType() != type)
      return bir::emitError(getEncodedSourceLocation(operand.start))
             << "operand has type " << value.getType() << ", expected " << type;
    state.operands.push_back(value);
  }
  return success();
}

ParseResult Parser::parseRegion(Region &region) {
  if (failed(parseToken(Token::l_brace, "expected '{'")))
    return failure();
  if (consumeIf(Token::r_brace))
    return success();

  unsigned blockNumber = 0;
  do {
    if (getToken().is(Token::caret_identifier)) {
      unsigned number;
      if (getTokenSpelling().drop_front(3).getAsInteger(10, number) ||
          number != blockNumber)
        return emitError("expected block number ") << blockNumber;
      consumeToken(Token::caret_identifier);
      if (failed(parseToken(Token::colon, "expected ':'")))
        return failure();
    }
    Block &block = region.emplaceBlock();
    ++blockNumber;
    while (getToken().isNot(Token::caret_identifier, Token::r_brace)) {
      Instruction *op;
      if (failed(parseStatement(block, op)))
        return failure();
    }
  } while (!consumeIf(Token::r_brace));
  return success();
}

ParseResult Parser::parseOperation(Block &block, SMLoc start, StringRef name,
                                   Instruction *&op) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (name.empty())
    return bir::emitError(getEncodedSourceLocation(start),
                          "expected non-empty operation name");
  InstructionState state(getEncodedSourceLocation(start), name);
  if (!state.name.isRegistered() && !config.allowsUnregisteredDialects())
    return bir::emitError(state.location)
           << "unregistered operation '" << name << "'";

  SmallVector<Operand, 2> operands;
  if (failed(parseToken(Token::l_paren, "expected '('")) ||
      failed(parseCommaSeparatedListUntil(Token::r_paren, [&] {
        return parseOperand(block, operands.emplace_back());
      })))
    return failure();

  DictionaryAttr properties;
  if (consumeIf(Token::less)) {
    if (failed(parseDictionary(properties)) ||
        failed(parseToken(Token::greater, "expected '>'")))
      return failure();
  }
  if (consumeIf(Token::l_paren)) {
    do {
      if (failed(parseRegion(*state.addRegion())))
        return failure();
    } while (consumeIf(Token::comma));
    if (failed(parseToken(Token::r_paren, "expected ')'")))
      return failure();
  }
  if (getToken().is(Token::l_brace)) {
    DictionaryAttr attrs;
    if (failed(parseDictionary(attrs)))
      return failure();
    state.addAttributes(attrs.getValue());
  }
  if (failed(parseToken(Token::colon, "expected ':'")) ||
      failed(resolveOperands(state, operands)) ||
      failed(parseToken(Token::arrow, "expected '->'")))
    return failure();
  if (parseFunctionResultTypes(state.types))
    return failure();

  Attribute loc = UnknownLoc::get(context);
  if (getToken().is(Token::kw_loc) && failed(parseLocation(loc)))
    return failure();
  op = Instruction::create(state);
  if (!op)
    return failure();
  block.push_back(op);
  if (properties && failed(op->setPropertiesFromAttr(properties)))
    return failure();
  locations.emplace_back(op, cast<LocationAttr>(loc));
  return success();
}

//===----------------------------------------------------------------------===//
// Custom expression assembly
//===----------------------------------------------------------------------===//

Instruction *Parser::create(Block &block, InstructionState &state) {
  Instruction *op = Instruction::create(state);
  if (op) {
    block.push_back(op);
    locations.emplace_back(op, UnknownLoc::get(context));
  }
  return op;
}

namespace {
class CustomOpAsmParser : public AsmParserImpl<OpAsmParser> {
public:
  CustomOpAsmParser(SMLoc nameLoc, Parser &parser, Block &block, Type expected,
                    bool isExpression)
      : AsmParserImpl<OpAsmParser>(nameLoc, parser), block(block),
        expected(expected), isExpression(isExpression) {}

  ParseResult parseOperand(Value &value, Type type = {}) override {
    return parser.parseExpression(block, value, type);
  }

  ParseResult
  parseOperandList(llvm::SmallVectorImpl<Value> &operands) override {
    if (parser.getToken().is(Token::r_paren))
      return success();
    return parser.parseCommaSeparatedList(
        [&] { return parseOperand(operands.emplace_back()); });
  }

  ParseResult parseRegion(Region &region) override {
    return parser.parseRegion(region);
  }

  ParseResult parseOptionalAttrDict(NamedAttrList &result) override {
    // In an expression the enclosing parentheses delimit the operation that
    // owns the trailing dictionary. Parse it with the location in parseSuffix.
    if (isExpression || parser.getToken().isNot(Token::l_brace))
      return success();
    DictionaryAttr attrs;
    if (parser.parseDictionary(attrs))
      return failure();
    result.append(attrs.getValue());
    return success();
  }

  bool isEndOfStatement() const override {
    if (parser.getToken().isAny(Token::eof, Token::r_brace,
                                Token::caret_identifier, Token::l_brace,
                                Token::kw_loc))
      return true;
    return parser.isAtStartOfLine();
  }

  Type getExpectedType() const override { return expected; }

private:
  Block &block;
  Type expected;
  bool isExpression;
};
} // namespace

std::optional<InstructionName>
Parser::parseCustomOperationName(StringRef opName) {
  if (auto opInfo = InstructionName::lookup(opName, context))
    return opInfo;

  // If the operation doesn't have a dialect prefix try using the default
  // dialect.
  StringRef dialectName = state.defaultDialectStack.back();
  if (dialectName.empty() || opName.contains('.'))
    return std::nullopt;
  return InstructionName::lookup((dialectName + "." + opName).str(), context);
}

ParseResult Parser::parseCustomOperation(SMLoc nameLoc, Block &block,
                                         InstructionState &state,
                                         Instruction *&op, Type expected,
                                         bool isExpression) {
  StringRef defaultDialect;
  if (auto *iface = state.name.getInterface<OpAsmOpInterface>())
    defaultDialect = iface->getDefaultDialect();
  this->state.defaultDialectStack.push_back(defaultDialect);
  llvm::scope_exit restoreDefaultDialect(
      [&]() { this->state.defaultDialectStack.pop_back(); });

  CustomOpAsmParser opParser(nameLoc, *this, block, expected, isExpression);
  auto parseAssemblyFn = state.name.getParseAssemblyFn();
  if (!parseAssemblyFn)
    return emitError(nameLoc, "operation '")
           << state.name << "' has no custom assembly form";
  if (parseAssemblyFn(opParser, state) || opParser.didEmitError())
    return failure();
  op = create(block, state);
  return success(op != nullptr);
}

ParseResult Parser::parsePrimary(Block &block, Value &value, Type expected) {
  SMLoc start = getToken().getLoc();
  if (consumeIf(Token::l_paren)) {
    if (failed(parseExpression(block, value, expected)))
      return failure();
    if (value.getOwner() && failed(parseSuffix(value.getOwner())))
      return failure();
    return parseToken(Token::r_paren, "expected ')'");
  }
  if (getToken().isAny(Token::l_square, Token::question)) {
    InstructionName name = getToken().is(Token::question)
                               ? InstructionName::get<Unknown>(context)
                               : InstructionName::get<Deref>(context);
    InstructionState state(getEncodedSourceLocation(start), name);
    Instruction *owner;
    if (parseCustomOperation(start, block, state, owner, expected,
                             /*isExpression=*/true))
      return failure();
    return parseResult(owner, start, value);
  }
  if (getToken().is(Token::eof))
    return emitError("expected expression");
  if (getToken().isAny(Token::integer, Token::floatliteral, Token::minus)) {
    Attribute attr;
    Type type;
    if (failed(parseNumber(attr, expected, &type)))
      return failure();
    InstructionState state(getEncodedSourceLocation(start),
                           InstructionName::get<Constant>(context));
    state.getOrAddProperties<Constant::Properties>().setValue(attr);
    state.types.push_back(type);
    value = create(block, state)->getResult(0);
    return success();
  }

  bool quoted = getToken().is(Token::string);
  Operand operand;
  if (failed(parseOperand(block, operand)))
    return failure();
  if (operand.value) {
    value = operand.value;
    return success();
  }
  auto opName = quoted ? std::nullopt : parseCustomOperationName(operand.name);
  if ((getToken().is(Token::l_paren) && !isAtStartOfLine()) ||
      (opName && opName->getParseAssemblyFn() &&
       getToken().isNot(Token::colon, Token::equal))) {
    if (!opName)
      return emitError(start, "unregistered operation '")
             << operand.name << "'";
    InstructionState state(getEncodedSourceLocation(start), *opName);
    Instruction *owner;
    if (failed(parseCustomOperation(start, block, state, owner, expected,
                                    /*isExpression=*/true)))
      return failure();
    return parseResult(owner, start, value);
  }
  Type type;
  if (consumeIf(Token::colon) && failed(parseType(type)))
    return failure();
  Value &binding = inputs[operand.name];
  if (!binding)
    binding = config.lookupInput(operand.name);
  if (!binding && type)
    binding = Value::createInput(operand.name, type);
  if (!binding)
    return bir::emitError(getEncodedSourceLocation(start))
           << "unknown input '" << operand.name << "'";
  if (type && type != binding.getType())
    return bir::emitError(getEncodedSourceLocation(start))
           << "input '" << operand.name << "' has type " << binding.getType()
           << ", expected " << type;
  value = binding;
  return success();
}

ParseResult Parser::parseExpression(Block &block, Value &value, Type expected,
                                    unsigned minPrecedence) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (failed(parsePrimary(block, value, expected)))
    return failure();

  while (true) {
    // A minus at the beginning of a line starts a new negative literal.
    if (getToken().is(Token::minus) && isAtStartOfLine())
      return success();
    auto op = config.getInfixOperator(getTokenSpelling());
    if (!op || OpAsmOpInterface::getAsmPrecedence(*op) < minPrecedence)
      return success();
    unsigned precedence = OpAsmOpInterface::getAsmPrecedence(*op);
    InstructionState state(getEncodedSourceLocation(getToken().getLoc()), *op);
    consumeToken();
    Value rhs;
    if (failed(parseExpression(block, rhs, value.getType(), precedence + 1)))
      return failure();
    state.addOperands({value, rhs});
    state.types.push_back(
        OpAsmOpInterface::getAsmResultType(*op, value.getType()));
    value = create(block, state)->getResult(0);
  }
}

ParseResult Parser::parseSuffix(Instruction *op) {
  if (getToken().is(Token::l_brace)) {
    DictionaryAttr attrs;
    if (failed(parseDictionary(attrs)))
      return failure();
    for (NamedAttribute attr : attrs) {
      if (op->getAttr(attr.getName()))
        return emitError("duplicate attribute '")
               << attr.getName().getValue() << "'";
      op->setAttr(attr.getName(), attr.getValue());
    }
  }
  if (getToken().is(Token::kw_loc)) {
    Attribute loc;
    if (failed(parseLocation(loc)))
      return failure();
    if (locations.empty() || locations.back().first != op ||
        !isa<UnknownLoc>(locations.back().second))
      return emitError("unexpected location");
    locations.back().second = cast<LocationAttr>(loc);
  }
  return success();
}

ParseResult Parser::parseStatement(Block &block, Instruction *&op) {
  if (failed(parseStatementImpl(block, op)))
    return failure();
  return parseSuffix(op);
}

ParseResult Parser::parseStatementImpl(Block &block, Instruction *&op) {
  SMLoc start = getToken().getLoc();
  if (getToken().is(Token::string)) {
    consumeToken();
    if (getToken().is(Token::l_paren))
      return parseOperation(block, start, getLastToken().getStringValue(), op);
    if (getToken().is(Token::error))
      return failure();
    resetToken(start.getPointer());
  }
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);

  if (isCurrentTokenAKeyword()) {
    StringRef name = getTokenSpelling();
    auto opName = parseCustomOperationName(name);
    if (opName && !opName->hasTrait<OpTrait::OneResult>()) {
      consumeToken();
      InstructionState state(getEncodedSourceLocation(start), *opName);
      return parseCustomOperation(start, block, state, op);
    }
  }

  Value lhs;
  if (failed(parseExpression(block, lhs)))
    return failure();
  if (getToken().is(Token::equal)) {
    InstructionState state(getEncodedSourceLocation(start),
                           InstructionName::get<Store>(context));
    state.addOperands(lhs);
    return parseCustomOperation(start, block, state, op);
  }
  op = lhs.getOwner();
  if (!op)
    return emitError("expected '=' or an expression");
  return success();
}

ParseResult Parser::parseBlock(Block &block) {
  while (getToken().isNot(Token::eof)) {
    Instruction *root;
    if (failed(parseStatement(block, root)) || failed(verify(root)))
      return failure();
    // Verifier diagnostics refer to the assembly. Preserve the program's
    // byte ranges, including unknown locations, in the resulting IR.
    for (auto [op, location] : locations)
      op->setLoc(location);
    locations.clear();
  }
  return success();
}

LogicalResult bir::parseSourceFile(const llvm::SourceMgr &sourceMgr,
                                   Block *block, const ParserConfig &config) {
  ParserState state(sourceMgr, config);
  Block parsed;
  if (failed(Parser(state).parseBlock(parsed)))
    return failure();
  while (!parsed.empty()) {
    Instruction *op = &parsed.front();
    op->remove();
    block->push_back(op);
  }
  return success();
}

LogicalResult bir::parseSourceString(llvm::StringRef sourceStr, Block *block,
                                     const ParserConfig &config,
                                     StringRef sourceName) {
  auto memBuffer =
      llvm::MemoryBuffer::getMemBuffer(sourceStr, sourceName,
                                       /*RequiresNullTerminator=*/false);
  if (!memBuffer)
    return failure();

  llvm::SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(std::move(memBuffer), SMLoc());
  return parseSourceFile(sourceMgr, block, config);
}
