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
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Alignment.h"
#include "llvm/Support/Endian.h"
#include "llvm/Support/SaveAndRestore.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
using namespace bir::detail;
using llvm::function_ref;

AsmParserCodeCompleteContext::~AsmParserCodeCompleteContext() = default;

ParserConfig::ParserConfig(BIRContext *context) : context(context) {
  DialectRegistry builtins;
  builtins.addOperations<
#define GET_OP_LIST
#include "bir/IR/BuiltinOps.cpp.inc"
      >();
  for (auto init : builtins.operations)
    addOperation(init(context));
}

ParserConfig::ParserConfig(BIRContext *context, const DialectRegistry &registry,
                           FallbackAsmResourceMap *fallbackResourceMap)
    : ParserConfig(context) {
  this->fallbackResourceMap = fallbackResourceMap;
  this->registry = &registry;
  for (auto init : registry.interfaces) {
    const auto *interface = init(context);
    dialectInterfaces.try_emplace(interface->getNamespace(), interface);
  }
  for (auto init : registry.operations)
    addOperation(init(context));
  for (const auto &create : registry.architectures)
    architectures.push_back(create(context));
}

const DialectRegistry::FlagAssembly *ParserConfig::getFlagAssembly() const {
  if (!registry)
    return nullptr;
  const auto &formats = registry->flagAssembly;
  if (architectures.empty() && formats.size() == 1)
    return &formats.begin()->second;
  if (architectures.size() != 1)
    return nullptr;
  auto it = formats.find(architectures.front()->getName());
  return it == formats.end() ? nullptr : &it->second;
}

Value ParserConfig::lookupInput(StringRef name) const {
  for (auto *arch : architectures)
    if (Value value = arch->lookupInput(name))
      return value;
  return {};
}

Value ParserConfig::getInputView(Value input, Type type) const {
  for (auto *arch : architectures)
    if (Value view = arch->getInputView(input, type))
      return view;
  return {};
}

void ParserConfig::addOperation(InstructionName name) {
  if (auto *syntax = name.getInterface<OpAsmOpInterface>())
    if (!syntax->getAsmOperator().empty())
      infixOperators.try_emplace(syntax->getAsmOperator(), name);
}

/// Parse a list of comma-separated items with an optional delimiter.  If a
/// delimiter is provided, then an empty list is allowed.  If not, then at
/// least one element will be parsed.
ParseResult
Parser::parseCommaSeparatedList(Delimiter delimiter,
                                function_ref<ParseResult()> parseElementFn,
                                StringRef contextMessage) {
  switch (delimiter) {
  case Delimiter::None:
    break;
  case Delimiter::OptionalParen:
    if (getToken().isNot(Token::l_paren))
      return success();
    [[fallthrough]];
  case Delimiter::Paren:
    if (parseToken(Token::l_paren, "expected '('" + contextMessage))
      return failure();
    // Check for empty list.
    if (consumeIf(Token::r_paren))
      return success();
    break;
  case Delimiter::OptionalLessGreater:
    // Check for absent list.
    if (getToken().isNot(Token::less))
      return success();
    [[fallthrough]];
  case Delimiter::LessGreater:
    if (parseToken(Token::less, "expected '<'" + contextMessage))
      return failure();
    // Check for empty list.
    if (consumeIf(Token::greater))
      return success();
    break;
  case Delimiter::OptionalSquare:
    if (getToken().isNot(Token::l_square))
      return success();
    [[fallthrough]];
  case Delimiter::Square:
    if (parseToken(Token::l_square, "expected '['" + contextMessage))
      return failure();
    // Check for empty list.
    if (consumeIf(Token::r_square))
      return success();
    break;
  case Delimiter::OptionalBraces:
    if (getToken().isNot(Token::l_brace))
      return success();
    [[fallthrough]];
  case Delimiter::Braces:
    if (parseToken(Token::l_brace, "expected '{'" + contextMessage))
      return failure();
    // Check for empty list.
    if (consumeIf(Token::r_brace))
      return success();
    break;
  }

  // Non-empty case starts with an element.
  if (parseElementFn())
    return failure();

  // Otherwise we have a list of comma separated elements.
  while (consumeIf(Token::comma)) {
    if (parseElementFn())
      return failure();
  }

  switch (delimiter) {
  case Delimiter::None:
    return success();
  case Delimiter::OptionalParen:
  case Delimiter::Paren:
    return parseToken(Token::r_paren, "expected ')'" + contextMessage);
  case Delimiter::OptionalLessGreater:
  case Delimiter::LessGreater:
    return parseToken(Token::greater, "expected '>'" + contextMessage);
  case Delimiter::OptionalSquare:
  case Delimiter::Square:
    return parseToken(Token::r_square, "expected ']'" + contextMessage);
  case Delimiter::OptionalBraces:
  case Delimiter::Braces:
    return parseToken(Token::r_brace, "expected '}'" + contextMessage);
  }
  llvm_unreachable("Unknown delimiter");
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
OptionalParseResult Parser::parseOptionalInteger(APInt &result) {
  // Parse `false` and `true` keywords as 0 and 1 respectively.
  if (consumeIf(Token::kw_false)) {
    result = false;
    return success();
  }
  if (consumeIf(Token::kw_true)) {
    result = true;
    return success();
  }

  Token curToken = getToken();
  if (curToken.isNot(Token::integer, Token::minus))
    return std::nullopt;

  bool negative = consumeIf(Token::minus);
  Token curTok = getToken();
  if (parseToken(Token::integer, "expected integer value"))
    return failure();

  StringRef spelling = curTok.getSpelling();
  bool isHex = spelling.size() > 1 && spelling[1] == 'x';
  if (spelling.getAsInteger(isHex ? 0 : 10, result))
    return emitError(curTok.getLoc(), "integer value too large");

  // Make sure we have a zero at the top so we return the right signedness.
  if (result.isNegative())
    result = result.zext(result.getBitWidth() + 1);

  // Process the negative sign if present.
  if (negative)
    result.negate();

  return success();
}

/// Parse an optional integer value only in decimal format from the stream.
OptionalParseResult Parser::parseOptionalDecimalInteger(APInt &result) {
  Token curToken = getToken();
  if (curToken.isNot(Token::integer, Token::minus)) {
    return std::nullopt;
  }

  bool negative = consumeIf(Token::minus);
  Token curTok = getToken();
  if (parseToken(Token::integer, "expected integer value")) {
    return failure();
  }

  StringRef spelling = curTok.getSpelling();
  // If the integer is in hexadecimal return only the 0. The lexer has already
  // moved past the entire hexidecimal encoded integer so we reset the lex
  // pointer to just past the 0 we actualy want to consume.
  if (spelling[0] == '0' && spelling.size() > 1 &&
      llvm::toLower(spelling[1]) == 'x') {
    result = 0;
    state.lex.resetPointer(spelling.data() + 1);
    consumeToken();
    return success();
  }

  if (spelling.getAsInteger(10, result))
    return emitError(curTok.getLoc(), "integer value too large");

  // Make sure we have a zero at the top so we return the right signedness.
  if (result.isNegative())
    result = result.zext(result.getBitWidth() + 1);

  // Process the negative sign if present.
  if (negative)
    result.negate();

  return success();
}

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

//===----------------------------------------------------------------------===//
// Code Completion
//===----------------------------------------------------------------------===//

ParseResult Parser::codeCompleteDialectName() {
  state.codeCompleteContext->completeDialectName();
  return failure();
}

ParseResult Parser::codeCompleteOperationName(StringRef dialectName) {
  // Perform some simple validation on the dialect name. This doesn't need to be
  // extensive, it's more of an optimization (to avoid checking completion
  // results when we know they will fail).
  if (dialectName.contains('.'))
    return failure();
  state.codeCompleteContext->completeOperationName(dialectName);
  return failure();
}

ParseResult Parser::codeCompleteDialectOrElidedOpName(SMLoc loc) {
  // Check to see if there is anything else on the current line. This check
  // isn't strictly necessary, but it does avoid unnecessarily triggering
  // completions for operations and dialects in situations where we don't want
  // them (e.g. at the end of an operation).
  auto shouldIgnoreOpCompletion = [&]() {
    const char *bufBegin = state.lex.getBufferBegin();
    if (loc.getPointer() == bufBegin)
      return false;
    const char *it = loc.getPointer() - 1;
    for (; it > bufBegin && *it != '\n'; --it)
      if (!StringRef(" \t\r").contains(*it))
        return true;
    return false;
  };
  if (shouldIgnoreOpCompletion())
    return failure();

  // The completion here is either for a dialect name, or an operation name
  // whose dialect prefix was elided. For this we simply invoke both of the
  // individual completion methods.
  (void)codeCompleteDialectName();
  return codeCompleteOperationName(state.defaultDialectStack.back());
}

ParseResult Parser::codeCompleteStringDialectOrOperationName(StringRef name) {
  // If the name is empty, this is the start of the string and contains the
  // dialect.
  if (name.empty())
    return codeCompleteDialectName();

  // Otherwise, we treat this as completing an operation name. The current name
  // is used as the dialect namespace.
  if (name.consume_back("."))
    return codeCompleteOperationName(name);
  return failure();
}

ParseResult Parser::codeCompleteExpectedTokens(ArrayRef<StringRef> tokens) {
  state.codeCompleteContext->completeExpectedTokens(tokens, /*optional=*/false);
  return failure();
}
ParseResult Parser::codeCompleteOptionalTokens(ArrayRef<StringRef> tokens) {
  state.codeCompleteContext->completeExpectedTokens(tokens, /*optional=*/true);
  return failure();
}

Attribute Parser::codeCompleteAttribute() {
  state.codeCompleteContext->completeAttribute(
      state.symbols.attributeAliasDefinitions);
  return {};
}
Type Parser::codeCompleteType() {
  state.codeCompleteContext->completeType(state.symbols.typeAliasDefinitions);
  return {};
}

Attribute
Parser::codeCompleteDialectSymbol(const llvm::StringMap<Attribute> &aliases) {
  state.codeCompleteContext->completeDialectAttributeOrAlias(aliases);
  return {};
}
Type Parser::codeCompleteDialectSymbol(const llvm::StringMap<Type> &aliases) {
  state.codeCompleteContext->completeDialectTypeOrAlias(aliases);
  return {};
}

FailureOr<AsmDialectResourceHandle>
Parser::parseResourceHandle(const OpAsmDialectInterface *dialect,
                            std::string &name) {
  assert(dialect && "expected valid dialect interface");
  SMLoc nameLoc = getToken().getLoc();
  if (failed(parseOptionalKeywordOrString(&name)))
    return emitError("expected identifier key for 'resource' entry");
  auto &resources = state.symbols.dialectResources;

  // If this is the first time encountering this handle, ask the dialect to
  // resolve a reference to this handle. This allows for us to remap the name of
  // the handle if necessary.
  std::pair<std::string, AsmDialectResourceHandle> &entry =
      resources[dialect][name];
  if (entry.first.empty()) {
    FailureOr<AsmDialectResourceHandle> result = dialect->declareResource(name);
    if (failed(result)) {
      return emitError(nameLoc)
             << "unknown 'resource' key '" << name << "' for dialect '"
             << dialect->getNamespace() << "'";
    }
    entry.first = dialect->getResourceKey(*result);
    entry.second = *result;
  }

  name = entry.first;
  return entry.second;
}

ParseResult Parser::parseName(std::string &name) {
  if (parseOptionalKeywordOrString(&name))
    return emitError("expected identifier or string");
  return success();
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

namespace {
/// This parser handles operations, their operands and nested regions.
class OperationParser : public Parser {
public:
  explicit OperationParser(ParserState &state) : Parser(state) {}
  ParseResult parseOperation(Block &block);
  ParseResult finalize();
  using UnresolvedOperand = OpAsmParser::UnresolvedOperand;
  using Operand = UnresolvedOperand;
  FailureOr<InstructionName> parseCustomOperationName();
  Instruction *parseGenericOperation(Block *insertBlock,
                                     Block::iterator insertPt);
  ParseResult parseGenericOperationAfterOpName(
      Block &block, InstructionState &result,
      std::optional<ArrayRef<UnresolvedOperand>> parsedOperandType =
          std::nullopt,
      std::optional<ArrayRef<Block *>> parsedSuccessors = std::nullopt,
      std::optional<MutableArrayRef<std::unique_ptr<Region>>> parsedRegions =
          std::nullopt,
      std::optional<ArrayRef<NamedAttribute>> parsedAttributes = std::nullopt,
      std::optional<DictionaryAttr> parsedPropertiesAttribute = std::nullopt,
      std::optional<FunctionType> parsedFnType = std::nullopt);

  ParseResult resolveOperand(const Operand &operand, Type type,
                             llvm::SmallVectorImpl<Value> &result);
  ParseResult parseRegion(Region &region);
  ParseResult parseSuccessor(Block *&dest);
  ParseResult parseSuccessors(llvm::SmallVectorImpl<Block *> &destinations);
  ParseResult parseExpression(Block &block, Value &value, Type expected = {},
                              unsigned minPrecedence = 0,
                              Operand *unresolved = nullptr);

private:
  ParseResult parseOperand(Block &block, Operand &operand);
  std::optional<InstructionName> parseCustomOperationName(StringRef name);
  ParseResult parseCustomOperation(SMLoc nameLoc, Block &block,
                                   InstructionState &state, Instruction *&op,
                                   Type expected = {},
                                   bool isExpression = false);
  ParseResult parseResult(Instruction *op, SMLoc start, Value &result);
  ParseResult parsePrimary(Block &block, Value &value, Type expected,
                           Operand *unresolved);
  ParseResult parseStatement(Block &block, Instruction *&op);
  ParseResult parseStatementImpl(Block &block, Instruction *&op);
  ParseResult parseSuffix(Instruction *op);
  Instruction *create(Block &block, InstructionState &state);
  ParseResult parseGenericOperation(Block &block, SMLoc start, StringRef name,
                                    Instruction *&op);

  ParseResult parseRegionBody(Region &region);
  ParseResult parseBlock(Block *&block);
  ParseResult parseBlockBody(Block *block);
  ParseResult codeCompleteBlock();
  /// This class represents a definition of a Block.
  struct BlockDefinition {
    /// A pointer to the defined Block.
    Block *block = nullptr;
    /// The location that the Block was defined at.
    SMLoc loc;
  };
  /// Returns the info for a block at the current scope for the given name.
  BlockDefinition &getBlockInfoByName(StringRef name) {
    return blocksByName.back()[name];
  }

  /// Insert a new forward reference to the given block.
  void insertForwardRef(Block *block, SMLoc loc) {
    forwardRef.back().try_emplace(block, loc);
  }

  /// Erase any forward reference to the given block.
  bool eraseForwardRef(Block *block) { return forwardRef.back().erase(block); }
  /// This keeps track of the block names as well as the location of the first
  /// reference for each nested name scope. This is used to diagnose invalid
  /// block references and memorize them.
  SmallVector<llvm::DenseMap<StringRef, BlockDefinition>, 2> blocksByName;
  SmallVector<llvm::DenseMap<Block *, SMLoc>, 2> forwardRef;

  Block *getBlockNamed(StringRef name, SMLoc loc);
  llvm::StringMap<Value> inputs;
  ParseResult parseTrailingLocationSpecifier(Instruction *op);
  ParseResult parseLocationAlias(LocationAttr &loc);
  struct DeferredLocInfo {
    SMLoc loc;
    StringRef identifier;
    size_t index;
  };
  SmallVector<DeferredLocInfo> deferredLocsReferences;
  SmallVector<std::pair<Instruction *, LocationAttr>> locations;
};
} // namespace

ParseResult OperationParser::parseOperand(Block &block, Operand &operand) {
  operand.start = getToken().getLoc();
  bool quoted = getToken().is(Token::string);
  if (failed(parseName(operand.name)))
    return failure();
  if (!quoted || getToken().isNot(Token::l_paren))
    return success();

  Instruction *owner;
  if (failed(parseGenericOperation(block, operand.start, operand.name, owner)))
    return failure();
  return parseResult(owner, operand.start, operand.value);
}

ParseResult OperationParser::parseResult(Instruction *owner, SMLoc start,
                                         Value &result) {
  if (owner->getNumResults() > 1 && parseSuffix(owner))
    return failure();

  unsigned index = 0;
  if (getToken().is(Token::hash_identifier) && !isAtStartOfLine()) {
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

ParseResult
OperationParser::resolveOperand(const Operand &operand, Type type,
                                llvm::SmallVectorImpl<Value> &result) {
  Value value = operand.value;
  if (!value) {
    Value &input = inputs[operand.name];
    if (!input)
      input = config.lookupInput(operand.name);
    if (!input && type)
      input = Value::createInput(operand.name, type);
    if (!input)
      return emitError(operand.start)
             << "unknown input '" << operand.name << "'";
    value = input;
    if (type && type != input.getType())
      if (Value view = config.getInputView(input, type))
        value = view;
  }
  if (type && value.getType() != type)
    return bir::emitError(getEncodedSourceLocation(operand.start))
           << "operand has type " << value.getType() << ", expected " << type;
  result.push_back(value);
  return success();
}

///
///   successor ::= block-id
///
ParseResult OperationParser::parseSuccessor(Block *&dest) {
  if (blocksByName.empty())
    return emitError("successor outside of a region");

  if (getToken().isCodeCompletion())
    return codeCompleteBlock();

  // Verify branch is identifier and get the matching block.
  if (!getToken().is(Token::caret_identifier))
    return emitWrongTokenError("expected block name");
  dest = getBlockNamed(getTokenSpelling(), getToken().getLoc());
  consumeToken();
  return success();
}

/// Parse a comma-separated list of operation successors in brackets.
///
///   successor-list ::= `[` successor (`,` successor )* `]`
///
ParseResult
OperationParser::parseSuccessors(llvm::SmallVectorImpl<Block *> &destinations) {
  if (parseToken(Token::l_square, "expected '['"))
    return failure();

  auto parseElt = [this, &destinations] {
    Block *dest = nullptr;
    ParseResult res = parseSuccessor(dest);
    destinations.push_back(dest);
    return res;
  };
  return parseCommaSeparatedListUntil(Token::r_square, parseElt,
                                      /*allowEmptyList=*/false);
}

ParseResult OperationParser::parseRegion(Region &region) {
  if (parseToken(Token::l_brace, "expected '{' to begin a region"))
    return failure();
  if (getToken().isNot(Token::r_brace) && parseRegionBody(region))
    return failure();
  consumeToken(Token::r_brace);
  return success();
}

ParseResult OperationParser::parseRegionBody(Region &region) {
  blocksByName.emplace_back();
  forwardRef.emplace_back();
  llvm::scope_exit cleanup([&] {
    for (auto &ref : forwardRef.back()) {
      ref.first->dropAllUses();
      delete ref.first;
    }
    forwardRef.pop_back();
    blocksByName.pop_back();
  });

  // Parse the first block directly to allow for it to be unnamed.
  auto owningBlock = std::make_unique<Block>();
  llvm::scope_exit failureCleanup([&] {
    if (owningBlock) {
      // If parsing failed, as indicated by the fact that `owningBlock` still
      // owns the block, drop all forward references from preceding operations
      // to definitions within the parsed block.
      owningBlock->dropAllUses();
    }
  });
  Block *block = owningBlock.get();
  if (state.asmState && getToken().isNot(Token::caret_identifier))
    state.asmState->addDefinition(block, getLastToken().getLocRange());

  if (parseBlock(block))
    return failure();

  // Parse the rest of the region.
  region.push_back(owningBlock.release());
  while (getToken().isNot(Token::r_brace)) {
    Block *newBlock = nullptr;
    if (parseBlock(newBlock))
      return failure();
    region.push_back(newBlock);
  }

  // Verify that all referenced blocks were defined.
  if (!forwardRef.back().empty()) {
    SmallVector<const char *, 4> errors;
    for (auto entry : forwardRef.back())
      errors.push_back(entry.second.getPointer());
    llvm::array_pod_sort(errors.begin(), errors.end());
    for (auto entry : errors)
      emitError(SMLoc::getFromPointer(entry),
                "reference to an undefined block");
    return failure();
  }
  return success();
}

ParseResult OperationParser::parseBlock(Block *&block) {
  // The first block of a region may already exist, if it does the caret
  // identifier is optional.
  if (block && getToken().isNot(Token::caret_identifier))
    return parseBlockBody(block);

  SMLoc nameLoc = getToken().getLoc();
  auto name = getTokenSpelling();
  if (parseToken(Token::caret_identifier, "expected block name"))
    return failure();

  // Define the block with the specified name.
  auto &blockAndLoc = getBlockInfoByName(name);
  blockAndLoc.loc = nameLoc;

  // Use a unique pointer for in-flight block being parsed. Release ownership
  // only in the case of a successful parse. This ensures that the Block
  // allocated is released if the parse fails and control returns early.
  std::unique_ptr<Block> inflightBlock;
  llvm::scope_exit cleanupOnFailure([&] {
    if (inflightBlock)
      inflightBlock->dropAllUses();
  });

  // If a block has yet to be set, this is a new definition. If the caller
  // provided a block, use it. Otherwise create a new one.
  if (!blockAndLoc.block) {
    if (block) {
      blockAndLoc.block = block;
    } else {
      inflightBlock = std::make_unique<Block>();
      blockAndLoc.block = inflightBlock.get();
    }

    // Otherwise, the block has a forward declaration. Forward declarations are
    // removed once defined, so if we are defining a existing block and it is
    // not a forward declaration, then it is a redeclaration. Fail if the block
    // was already defined.
  } else if (!eraseForwardRef(blockAndLoc.block)) {
    return emitError(nameLoc, "redefinition of block '") << name << "'";
  } else {
    // This was a forward reference block that is now floating. Keep track of it
    // as inflight in case of error, so that it gets cleaned up properly.
    inflightBlock.reset(blockAndLoc.block);
  }

  block = blockAndLoc.block;
  if (state.asmState)
    state.asmState->addDefinition(block, getLastToken().getLocRange());

  if (parseToken(Token::colon, "expected ':' after block name"))
    return failure();

  // Parse the body of the block.
  ParseResult res = parseBlockBody(block);

  // If parsing was successful, drop the inflight block. We relinquish ownership
  // back up to the caller.
  if (succeeded(res))
    (void)inflightBlock.release();
  return res;
}

ParseResult OperationParser::parseBlockBody(Block *block) {
  Instruction *op;

  // Parse the list of operations that make up the body of the block.
  while (getToken().isNot(Token::caret_identifier, Token::r_brace))
    if (parseStatement(*block, op))
      return failure();

  return success();
}

/// Get the block with the specified name, creating it if it doesn't already
/// exist.  The location specified is the point of use, which allows
/// us to diagnose references to blocks that are not defined precisely.
Block *OperationParser::getBlockNamed(StringRef name, SMLoc loc) {
  BlockDefinition &blockDef = getBlockInfoByName(name);
  if (!blockDef.block) {
    blockDef = {new Block(), loc};
    insertForwardRef(blockDef.block, blockDef.loc);
  }

  if (state.asmState)
    state.asmState->addUses(blockDef.block, getToken().getLocRange());
  return blockDef.block;
}

ParseResult OperationParser::codeCompleteBlock() {
  // Don't provide completions if the token isn't empty, e.g. this avoids
  // weirdness when we encounter a `.` within the identifier.
  StringRef spelling = getTokenSpelling();
  if (!(spelling.empty() || spelling == "^"))
    return failure();

  for (const auto &it : blocksByName.back())
    state.codeCompleteContext->appendBlockCompletion(it.first);
  return failure();
}

ParseResult OperationParser::parseGenericOperationAfterOpName(
    Block &block, InstructionState &result,
    std::optional<ArrayRef<UnresolvedOperand>> parsedOperandUseInfo,
    std::optional<ArrayRef<Block *>> parsedSuccessors,
    std::optional<MutableArrayRef<std::unique_ptr<Region>>> parsedRegions,
    std::optional<ArrayRef<NamedAttribute>> parsedAttributes,
    std::optional<DictionaryAttr> propertiesAttribute,
    std::optional<FunctionType> parsedFnType) {

  // Parse the operand list, if not explicitly provided.
  SmallVector<UnresolvedOperand, 8> opInfo;
  if (!parsedOperandUseInfo) {
    if (parseToken(Token::l_paren, "expected '(' to start operand list") ||
        parseCommaSeparatedListUntil(Token::r_paren, [&] {
          return parseOperand(block, opInfo.emplace_back());
        }))
      return failure();
    parsedOperandUseInfo = opInfo;
  }

  // Parse the successor list, if not explicitly provided.
  if (!parsedSuccessors) {
    if (getToken().is(Token::l_square)) {
      // Check if the operation is not a known terminator.
      if (!result.name.mightHaveTrait<OpTrait::IsTerminator>())
        return emitError("successors in non-terminator");

      SmallVector<Block *, 2> successors;
      if (parseSuccessors(successors))
        return failure();
      result.addSuccessors(successors);
    }
  } else {
    result.addSuccessors(*parsedSuccessors);
  }

  // Parse the properties, if not explicitly provided.
  if (propertiesAttribute) {
    result.propertiesAttr = *propertiesAttribute;
  } else if (consumeIf(Token::less)) {
    if (parseDictionary(result.propertiesAttr))
      return failure();
    if (parseToken(Token::greater, "expected '>' to close properties"))
      return failure();
  }
  // Parse the region list, if not explicitly provided.
  if (!parsedRegions) {
    if (consumeIf(Token::l_paren)) {
      do {
        if (parseRegion(*result.addRegion()))
          return failure();
      } while (consumeIf(Token::comma));
      if (parseToken(Token::r_paren, "expected ')' to end region list"))
        return failure();
    }
  } else {
    result.addRegions(*parsedRegions);
  }

  // Parse the attributes, if not explicitly provided.
  if (!parsedAttributes) {
    if (getToken().is(Token::l_brace)) {
      if (parseAttributeDict(result.attributes))
        return failure();
    }
  } else {
    result.addAttributes(*parsedAttributes);
  }

  // Parse the operation type, if not explicitly provided.
  Location typeLoc = result.location;
  if (!parsedFnType) {
    if (parseToken(Token::colon, "expected ':' followed by operation type"))
      return failure();

    typeLoc = getEncodedSourceLocation(getToken().getLoc());
    Type type;
    if (parseType(type))
      return failure();
    auto fnType = dyn_cast<FunctionType>(type);
    if (!fnType)
      return bir::emitError(typeLoc, "expected function type");

    parsedFnType = fnType;
  }

  result.addTypes(parsedFnType->getResults());

  // Check that we have the right number of types for the operands.
  ArrayRef<Type> operandTypes = parsedFnType->getInputs();
  if (operandTypes.size() != parsedOperandUseInfo->size()) {
    StringRef plural = parsedOperandUseInfo->size() == 1 ? "" : "s";
    return bir::emitError(typeLoc, "expected ")
           << parsedOperandUseInfo->size() << " operand type" << plural
           << " but had " << operandTypes.size();
  }

  // Resolve all of the operands.
  for (unsigned i = 0, e = parsedOperandUseInfo->size(); i != e; ++i) {
    if (resolveOperand((*parsedOperandUseInfo)[i], operandTypes[i],
                       result.operands))
      return failure();
  }

  return success();
}

Instruction *OperationParser::parseGenericOperation(Block *insertBlock,
                                                    Block::iterator insertPt) {
  if (getToken().isNot(Token::string)) {
    emitWrongTokenError("expected operation name in quotes");
    return nullptr;
  }
  SMLoc loc = getToken().getLoc();
  std::string name = getToken().getStringValue();
  consumeToken(Token::string);
  Block parsed;
  Instruction *op;
  if (parseGenericOperation(parsed, loc, name, op))
    return nullptr;
  while (!parsed.empty()) {
    Instruction *nested = &parsed.front();
    nested->remove();
    insertBlock->insert(insertPt, nested);
  }
  return op;
}

ParseResult OperationParser::parseGenericOperation(Block &block, SMLoc start,
                                                   StringRef name,
                                                   Instruction *&op) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (name.empty())
    return bir::emitError(getEncodedSourceLocation(start),
                          "expected non-empty operation name");
  if (name.contains('\0'))
    return emitError(start, "null character not allowed in operation name");
  InstructionState state(getEncodedSourceLocation(start), name);
  if (!state.name.isRegistered() && !config.allowsUnregisteredDialects())
    return bir::emitError(state.location)
           << "unregistered operation '" << name << "'";

  Token nameTok = getLastToken();
  if (parseGenericOperationAfterOpName(block, state))
    return failure();

  op = create(block, state);
  if (!op)
    return failure();
  if (parseTrailingLocationSpecifier(op))
    return failure();
  if (this->state.asmState)
    this->state.asmState->finalizeOperationDefinition(
        op, nameTok.getLocRange(), getLastToken().getEndLoc());
  return success();
}

//===----------------------------------------------------------------------===//
// Custom expression assembly
//===----------------------------------------------------------------------===//

Instruction *OperationParser::create(Block &block, InstructionState &state) {
  Instruction *op = Instruction::create(state);
  if (op) {
    if (state.propertiesAttr &&
        failed(op->setPropertiesFromAttr(state.propertiesAttr))) {
      op->destroy();
      return nullptr;
    }
    block.push_back(op);
    locations.emplace_back(op, LocationAttr());
  }
  return op;
}

namespace {
class CustomOpAsmParser : public AsmParserImpl<OpAsmParser> {
public:
  CustomOpAsmParser(SMLoc nameLoc, OperationParser &parser, Block &block,
                    Type expected, bool isExpression)
      : AsmParserImpl<OpAsmParser>(nameLoc, parser), parser(parser),
        block(block), expected(expected), isExpression(isExpression) {}

  /// Parse an instance of the operation described by 'opDefinition' into the
  /// provided operation state.
  ParseResult parseOperation(InstructionState &opState) {
    allowFlagNames = opState.name.hasInterface<FlagsInterface>();
    if (opState.name.getParseAssemblyFn()(*this, opState))
      return failure();
    // Verify that the parsed attributes does not have duplicate attributes.
    // This can happen if an attribute set during parsing is also specified in
    // the attribute dictionary in the assembly, or the attribute is set
    // multiple during parsing.
    std::optional<NamedAttribute> duplicate =
        opState.attributes.findDuplicate();
    if (duplicate)
      return emitError(getNameLoc(), "attribute '")
             << duplicate->getName().getValue()
             << "' occurs more than once in the attribute list";
    return success();
  }

  ParseResult
  parseOptionalLocationSpecifier(std::optional<Location> &result) override {
    if (!parser.getToken().is(Token::kw_loc))
      return success();
    Attribute loc;
    if (parser.parseAttribute(loc))
      return failure();
    result = cast<LocationAttr>(loc);
    return success();
  }

  ParseResult parseGenericOperationAfterOpName(
      InstructionState &result,
      std::optional<ArrayRef<UnresolvedOperand>> parsedUnresolvedOperands,
      std::optional<ArrayRef<Block *>> parsedSuccessors,
      std::optional<MutableArrayRef<std::unique_ptr<Region>>> parsedRegions,
      std::optional<ArrayRef<NamedAttribute>> parsedAttributes,
      std::optional<DictionaryAttr> parsedPropertiesAttribute,
      std::optional<FunctionType> parsedFnType) final {
    return parser.parseGenericOperationAfterOpName(
        block, result, parsedUnresolvedOperands, parsedSuccessors,
        parsedRegions, parsedAttributes, parsedPropertiesAttribute,
        parsedFnType);
  }

  Instruction *parseGenericOperation(Block *insertBlock,
                                     Block::iterator insertPt) override {
    return parser.parseGenericOperation(insertBlock, insertPt);
  }
  FailureOr<InstructionName> parseCustomOperationName() override {
    return parser.parseCustomOperationName();
  }

  ParseResult parseOperand(Value &value, Type type = {}) override {
    return parser.parseExpression(block, value, type);
  }

  ParseResult parseOperand(UnresolvedOperand &operand,
                           bool allowType) override {
    operand.start = getCurrentLocation();
    return parser.parseExpression(block, operand.value, {}, 0,
                                  allowType ? nullptr : &operand);
  }
  ParseResult resolveOperand(const UnresolvedOperand &operand, Type type,
                             llvm::SmallVectorImpl<Value> &result) override {
    return parser.resolveOperand(operand, type, result);
  }

  bool isOperandStart() const {
    return (!isEndOfStatement() ||
            parser.getLastToken().isAny(Token::l_paren, Token::l_square,
                                        Token::less)) &&
           (parser.isCurrentTokenAKeyword() ||
            parser.getToken().isAny(
                Token::l_paren, Token::l_square, Token::question, Token::string,
                Token::integer, Token::floatliteral, Token::minus));
  }

  OptionalParseResult parseOptionalOperand(UnresolvedOperand &operand,
                                           bool allowType) override {
    if (!isOperandStart())
      return std::nullopt;
    return parseOperand(operand, allowType);
  }

  ParseResult parseOperandList(llvm::SmallVectorImpl<UnresolvedOperand> &result,
                               Delimiter delimiter = Delimiter::None,
                               bool allowType = false,
                               int requiredOperandCount = -1) override {
    // The no-delimiter case has some special handling for better diagnostics.
    if (delimiter == Delimiter::None) {
      // parseCommaSeparatedList doesn't handle the missing case for "none",
      // so we handle it custom here.
      Token tok = parser.getToken();
      if (!isOperandStart()) {
        // If we didn't require any operands or required exactly zero (weird)
        // then this is success.
        if (requiredOperandCount == -1 || requiredOperandCount == 0)
          return success();

        // Otherwise, try to produce a nice error message.
        if (tok.isAny(Token::l_paren, Token::l_square))
          return parser.emitError("unexpected delimiter");
        return parser.emitWrongTokenError("expected operand");
      }
    }

    auto parseOneOperand = [&]() -> ParseResult {
      return parseOperand(result.emplace_back(), allowType);
    };

    auto startLoc = parser.getToken().getLoc();
    if (parser.parseCommaSeparatedList(delimiter, parseOneOperand,
                                       " in operand list"))
      return failure();

    // Check that we got the expected # of elements.
    if (requiredOperandCount != -1 &&
        result.size() != static_cast<size_t>(requiredOperandCount))
      return emitError(startLoc, "expected ")
             << requiredOperandCount << " operands";
    return success();
  }

  ParseResult
  parseOperandList(llvm::SmallVectorImpl<Value> &operands) override {
    if (parser.getToken().isAny(Token::r_paren, Token::r_square, Token::greater,
                                Token::colon, Token::arrow) ||
        isEndOfStatement())
      return success();
    return parser.parseCommaSeparatedList(
        [&] { return parseOperand(operands.emplace_back()); });
  }

  ParseResult parseSuccessor(Block *&dest) override {
    return parser.parseSuccessor(dest);
  }

  OptionalParseResult parseOptionalSuccessor(Block *&dest) override {
    if (parser.getToken().isNot(Token::caret_identifier))
      return std::nullopt;
    return parser.parseSuccessor(dest);
  }

  ParseResult parseRegion(Region &region) override {
    return parser.parseRegion(region);
  }

  OptionalParseResult parseOptionalRegion(Region &region) override {
    if (parser.getToken().isNot(Token::l_brace))
      return std::nullopt;
    return parseRegion(region);
  }
  OptionalParseResult
  parseOptionalRegion(std::unique_ptr<Region> &region) override {
    if (parser.getToken().isNot(Token::l_brace))
      return std::nullopt;
    region = std::make_unique<Region>();
    return parseRegion(*region);
  }

  ParseResult parseOptionalAttrDictWithKeyword(NamedAttrList &result) override {
    if (failed(parseOptionalKeyword("attributes")))
      return success();
    if (parser.getToken().isNot(Token::l_brace))
      return parser.emitError("expected '{'");
    return parseOptionalAttrDict(result, false);
  }
  ParseResult parseOptionalAttrDict(NamedAttrList &result,
                                    bool isTrailing) override {
    // In an expression the enclosing parentheses delimit the operation that
    // owns the trailing dictionary. Parse it with the location in parseSuffix.
    if ((isExpression && isTrailing) || parser.getToken().isNot(Token::l_brace))
      return success();
    return parser.parseAttributeDict(result, allowFlagNames);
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
  OperationParser &parser;
  Block &block;
  Type expected;
  bool isExpression;
  bool allowFlagNames = false;
};
} // namespace

FailureOr<InstructionName> OperationParser::parseCustomOperationName() {
  Token nameTok = getToken();
  // Accept keywords here as they may be interpreted as a shortened operation
  // name, e.g., `dialect.keyword` can be spelled as just `keyword` within a
  // region of an operation from `dialect`.
  if (nameTok.getKind() != Token::bare_identifier && !nameTok.isKeyword())
    return (emitError("expected bare identifier or keyword"), failure());
  StringRef opName = nameTok.getSpelling();
  if (opName.empty())
    return (emitError("empty operation name is invalid"), failure());
  consumeToken();

  if (getToken().isCodeCompletion() && opName.ends_with("."))
    return codeCompleteOperationName(opName.drop_back());
  if (auto info = parseCustomOperationName(opName))
    return *info;
  return InstructionName(opName, context);
}

std::optional<InstructionName>
OperationParser::parseCustomOperationName(StringRef opName) {
  if (auto opInfo = InstructionName::lookup(opName, context))
    return opInfo;

  // If the operation doesn't have a dialect prefix try using the default
  // dialect.
  StringRef dialectName = state.defaultDialectStack.back();
  if (dialectName.empty() || opName.contains('.'))
    return std::nullopt;
  return InstructionName::lookup((dialectName + "." + opName).str(), context);
}

ParseResult OperationParser::parseCustomOperation(SMLoc nameLoc, Block &block,
                                                  InstructionState &state,
                                                  Instruction *&op,
                                                  Type expected,
                                                  bool isExpression) {
  StringRef defaultDialect;
  if (auto *iface = state.name.getInterface<OpAsmOpInterface>())
    defaultDialect = iface->getDefaultDialect();
  this->state.defaultDialectStack.push_back(defaultDialect);
  llvm::scope_exit restoreDefaultDialect(
      [&]() { this->state.defaultDialectStack.pop_back(); });

  Token nameTok = nameLoc == getToken().getLoc() ? getToken() : getLastToken();
  CustomOpAsmParser opParser(nameLoc, *this, block, expected, isExpression);
  auto parseAssemblyFn = state.name.getParseAssemblyFn();
  if (!parseAssemblyFn)
    return emitError(nameLoc, "operation '")
           << state.name << "' has no custom assembly form";
  if (opParser.parseOperation(state) || opParser.didEmitError())
    return failure();
  op = create(block, state);
  if (op && this->state.asmState)
    this->state.asmState->finalizeOperationDefinition(
        op, nameTok.getLocRange(), getLastToken().getEndLoc());
  return success(op != nullptr);
}

ParseResult OperationParser::parsePrimary(Block &block, Value &value,
                                          Type expected, Operand *unresolved) {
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
    Token nameTok = getToken();
    Attribute attr;
    Type type;
    if (failed(parseNumber(attr, expected, &type)))
      return failure();
    InstructionState state(getEncodedSourceLocation(start),
                           InstructionName::get<Constant>(context));
    state.getOrAddProperties<Constant::Properties>().setValue(attr);
    state.types.push_back(type);
    Instruction *inst = create(block, state);
    if (!inst)
      return failure();
    if (this->state.asmState)
      this->state.asmState->finalizeOperationDefinition(
          inst, nameTok.getLocRange(), getLastToken().getEndLoc());
    value = inst->getResult(0);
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
  if ((!unresolved && getToken().is(Token::l_paren) && !isAtStartOfLine()) ||
      (opName && opName->getParseAssemblyFn() &&
       getToken().isNot(Token::equal))) {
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
  if (unresolved && !config.getInfixOperator(getTokenSpelling())) {
    unresolved->name = std::move(operand.name);
    return success();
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
  if (type && type != binding.getType()) {
    if ((value = config.getInputView(binding, type)))
      return success();
    return bir::emitError(getEncodedSourceLocation(start))
           << "input '" << operand.name << "' has type " << binding.getType()
           << ", expected " << type;
  }
  value = binding;
  return success();
}

ParseResult OperationParser::parseExpression(Block &block, Value &value,
                                             Type expected,
                                             unsigned minPrecedence,
                                             Operand *unresolved) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (failed(parsePrimary(block, value, expected, unresolved)))
    return failure();
  if (unresolved && !value)
    return success();

  while (true) {
    // A minus at the beginning of a line starts a new negative literal.
    if (getToken().is(Token::minus) && isAtStartOfLine())
      return success();
    auto op = config.getInfixOperator(getTokenSpelling());
    if (!op || OpAsmOpInterface::getAsmPrecedence(*op) < minPrecedence)
      return success();
    unsigned precedence = OpAsmOpInterface::getAsmPrecedence(*op);
    Token nameTok = getToken();
    InstructionState state(getEncodedSourceLocation(getToken().getLoc()), *op);
    consumeToken();
    Value rhs;
    if (failed(parseExpression(block, rhs, value.getType(), precedence + 1)))
      return failure();
    state.addOperands({value, rhs});
    state.types.push_back(
        OpAsmOpInterface::getAsmResultType(*op, value.getType()));
    Instruction *inst = create(block, state);
    if (!inst)
      return failure();
    if (this->state.asmState)
      this->state.asmState->finalizeOperationDefinition(
          inst, nameTok.getLocRange(), getLastToken().getEndLoc());
    value = inst->getResult(0);
  }
}

ParseResult OperationParser::parseSuffix(Instruction *op) {
  if (getToken().is(Token::l_brace)) {
    SMLoc attrsLoc = getToken().getLoc();
    NamedAttrList attrs;
    if (failed(parseAttributeDict(attrs, isa<FlagsInterface>(op))))
      return failure();
    for (NamedAttribute attr : attrs) {
      if (op->getAttr(attr.getName()))
        return emitError(attrsLoc, "duplicate attribute '")
               << attr.getName().getValue() << "'";
      op->setAttr(attr.getName(), attr.getValue());
    }
  }
  return parseTrailingLocationSpecifier(op);
}

ParseResult OperationParser::parseLocationAlias(LocationAttr &loc) {
  Token tok = getToken();
  consumeToken(Token::hash_identifier);
  StringRef identifier = tok.getSpelling().drop_front();
  assert(!identifier.contains('.') &&
         "unexpected dialect attribute token, expected alias");

  if (state.asmState)
    state.asmState->addAttrAliasUses(identifier, tok.getLocRange());

  // If this alias can be resolved, do it now.
  Attribute attr = state.symbols.attributeAliasDefinitions.lookup(identifier);
  if (attr) {
    if (!(loc = dyn_cast<LocationAttr>(attr)))
      return emitError(tok.getLoc())
             << "expected location, but found '" << attr << "'";
  } else {
    // Otherwise, remember this operation and resolve its location later.
    loc = UnknownLoc::get(context);
    deferredLocsReferences.push_back(
        {tok.getLoc(), identifier, locations.size() - 1});
  }
  return success();
}

ParseResult OperationParser::parseTrailingLocationSpecifier(Instruction *op) {
  // If there is a 'loc' we parse a trailing location.
  if (!consumeIf(Token::kw_loc))
    return success();
  if (locations.empty() || locations.back().first != op ||
      locations.back().second)
    return emitError("unexpected location");
  if (parseToken(Token::l_paren, "expected '(' in location"))
    return failure();
  Token tok = getToken();

  // Check to see if we are parsing a location alias. We are parsing a location
  // alias if the token is a hash identifier *without* a dot in it - the dot
  // signifies a dialect attribute. Otherwise, we parse the location directly.
  LocationAttr directLoc;
  if (tok.is(Token::hash_identifier) && !tok.getSpelling().contains('.')) {
    if (parseLocationAlias(directLoc))
      return failure();
  } else if (parseLocationInstance(directLoc)) {
    return failure();
  }

  if (parseToken(Token::r_paren, "expected ')' in location"))
    return failure();

  locations.back().second = directLoc;
  return success();
}

ParseResult OperationParser::parseStatement(Block &block, Instruction *&op) {
  if (failed(parseStatementImpl(block, op)))
    return failure();
  return parseSuffix(op);
}

ParseResult OperationParser::parseStatementImpl(Block &block,
                                                Instruction *&op) {
  SMLoc start = getToken().getLoc();
  Token nameTok = getToken();
  if (nameTok.isCodeCompletionFor(Token::string))
    return codeCompleteStringDialectOrOperationName(nameTok.getStringValue());
  if (nameTok.isCodeCompletion())
    return codeCompleteDialectOrElidedOpName(start);
  if (getToken().is(Token::string)) {
    consumeToken();
    if (getToken().is(Token::l_paren))
      return parseGenericOperation(block, start,
                                   getLastToken().getStringValue(), op);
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
    if (!opName && name.ends_with(".")) {
      consumeToken();
      if (getToken().isCodeCompletion())
        return codeCompleteOperationName(name.drop_back());
      resetToken(start.getPointer());
    }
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
    return parseCustomOperation(getToken().getLoc(), block, state, op);
  }
  op = lhs.getOwner();
  if (!op)
    return emitError("expected '=' or an expression");
  return success();
}

ParseResult OperationParser::parseOperation(Block &block) {
  Instruction *root;
  if (parseStatement(block, root))
    return failure();
  return verify(root);
}

ParseResult OperationParser::finalize() {
  // Resolve the locations of any deferred operations.
  auto &attributeAliases = state.symbols.attributeAliasDefinitions;
  for (auto &locInfo : deferredLocsReferences) {
    Attribute attr = attributeAliases.lookup(locInfo.identifier);
    if (!attr)
      return this->emitError(locInfo.loc)
             << "operation location alias was never defined";
    auto locAttr = dyn_cast<LocationAttr>(attr);
    if (!locAttr)
      return this->emitError(locInfo.loc)
             << "expected location, but found '" << attr << "'";
    locations[locInfo.index].second = locAttr;
  }
  // Verifier diagnostics refer to the assembly. Preserve the program's
  // byte ranges, including unknown locations, in the resulting IR.
  for (auto [op, location] : locations)
    op->setLoc(location ? location : UnknownLoc::get(context));
  return success();
}

//===----------------------------------------------------------------------===//
// TopLevelOperationParser
//===----------------------------------------------------------------------===//

namespace {
/// This parser handles entities that are only valid at the top level of the
/// file.
class TopLevelOperationParser : public Parser {
public:
  explicit TopLevelOperationParser(ParserState &state) : Parser(state) {}

  /// Parse a set of operations into the end of the given Block.
  ParseResult parse(Block *topLevelBlock);

private:
  /// Parse an attribute alias declaration.
  ///
  ///   attribute-alias-def ::= '#' alias-name `=` attribute-value
  ///
  ParseResult parseAttributeAliasDef();

  /// Parse a type alias declaration.
  ///
  ///   type-alias-def ::= '!' alias-name `=` type
  ///
  ParseResult parseTypeAliasDef();

  /// Parse a file-level metadata dictionary.
  ParseResult parseFileMetadataDictionary();

  /// Parse a resource metadata dictionary.
  ParseResult parseResourceFileMetadata(
      llvm::function_ref<ParseResult(StringRef, SMLoc)> parseBody);
  ParseResult parseDialectResourceFileMetadata();
  ParseResult parseExternalResourceFileMetadata();
};

/// This class represents an implementation of a resource entry for the BIR
/// textual format.
class ParsedResourceEntry : public AsmParsedResourceEntry {
public:
  ParsedResourceEntry(std::string key, SMLoc keyLoc, Token value, Parser &p)
      : key(std::move(key)), keyLoc(keyLoc), value(value), p(p) {}
  ~ParsedResourceEntry() override = default;

  StringRef getKey() const final { return key; }

  InFlightDiagnostic emitError() const final { return p.emitError(keyLoc); }

  AsmResourceEntryKind getKind() const final {
    if (value.isAny(Token::kw_true, Token::kw_false))
      return AsmResourceEntryKind::Bool;
    return value.getSpelling().starts_with("\"0x")
               ? AsmResourceEntryKind::Blob
               : AsmResourceEntryKind::String;
  }

  FailureOr<bool> parseAsBool() const final {
    if (value.is(Token::kw_true))
      return true;
    if (value.is(Token::kw_false))
      return false;
    return p.emitError(value.getLoc(),
                       "expected 'true' or 'false' value for key '" + key +
                           "'");
  }

  FailureOr<std::string> parseAsString() const final {
    if (value.isNot(Token::string))
      return p.emitError(value.getLoc(),
                         "expected string value for key '" + key + "'");
    return value.getStringValue();
  }

  FailureOr<AsmResourceBlob>
  parseAsBlob(BlobAllocatorFn allocator) const final {
    // Blob data within then textual format is represented as a hex string.
    // TODO: We could avoid an additional alloc+copy here if we pre-allocated
    // the buffer to use during hex processing.
    std::optional<std::string> blobData =
        value.is(Token::string) ? value.getHexStringValue() : std::nullopt;
    if (!blobData)
      return p.emitError(value.getLoc(),
                         "expected hex string blob for key '" + key + "'");

    // Extract the alignment of the blob data, which gets stored at the
    // beginning of the string.
    if (blobData->size() < sizeof(uint32_t)) {
      return p.emitError(value.getLoc(),
                         "expected hex string blob for key '" + key +
                             "' to encode alignment in first 4 bytes");
    }
    llvm::support::ulittle32_t align;
    memcpy(&align, blobData->data(), sizeof(uint32_t));
    if ((!align && blobData->size() != sizeof(uint32_t)) ||
        (align && !llvm::isPowerOf2_32(align))) {
      return p.emitError(value.getLoc(),
                         "expected hex string blob for key '" + key +
                             "' to encode alignment in first 4 bytes, but got "
                             "non-power-of-2 value: " +
                             Twine(align));
    }

    // Get the data portion of the blob.
    StringRef data = StringRef(*blobData).drop_front(sizeof(uint32_t));
    if (data.empty())
      return AsmResourceBlob();

    // Allocate memory for the blob using the provided allocator and copy the
    // data into it.
    AsmResourceBlob blob = allocator(data.size(), align);
    assert(llvm::isAddrAligned(llvm::Align(align), blob.getData().data()) &&
           blob.isMutable() &&
           "blob allocator did not return a properly aligned address");
    memcpy(blob.getMutableData().data(), data.data(), data.size());
    return blob;
  }

private:
  std::string key;
  SMLoc keyLoc;
  Token value;
  Parser &p;
};
} // namespace

ParseResult TopLevelOperationParser::parseAttributeAliasDef() {
  assert(getToken().is(Token::hash_identifier));
  SMRange location = getToken().getLocRange();
  StringRef aliasName = getTokenSpelling().drop_front();

  // Check for redefinitions.
  if (state.symbols.attributeAliasDefinitions.count(aliasName) > 0)
    return emitError("redefinition of attribute alias id '" + aliasName + "'");

  // Make sure this isn't invading the dialect attribute namespace.
  if (aliasName.contains('.'))
    return emitError("attribute names with a '.' are reserved for "
                     "dialect-defined names");

  consumeToken(Token::hash_identifier);

  // Parse the '='.
  if (parseToken(Token::equal, "expected '=' in attribute alias definition"))
    return failure();

  // Parse the attribute value.
  Attribute attr;
  if (parseAttribute(attr))
    return failure();

  // Register this alias with the parser state.
  if (state.asmState)
    state.asmState->addAttrAliasDefinition(aliasName, location, attr);
  state.symbols.attributeAliasDefinitions[aliasName] = attr;
  return success();
}

ParseResult TopLevelOperationParser::parseTypeAliasDef() {
  assert(getToken().is(Token::exclamation_identifier));
  SMRange location = getToken().getLocRange();
  StringRef aliasName = getTokenSpelling().drop_front();

  // Check for redefinitions.
  if (state.symbols.typeAliasDefinitions.count(aliasName) > 0)
    return emitError("redefinition of type alias id '" + aliasName + "'");

  // Make sure this isn't invading the dialect type namespace.
  if (aliasName.contains('.'))
    return emitError("type names with a '.' are reserved for "
                     "dialect-defined names");

  consumeToken(Token::exclamation_identifier);

  // Parse the '='.
  if (parseToken(Token::equal, "expected '=' in type alias definition"))
    return failure();

  // Parse the type.
  Type aliasedType;
  if (parseType(aliasedType))
    return failure();

  // Register this alias with the parser state.
  if (state.asmState)
    state.asmState->addTypeAliasDefinition(aliasName, location, aliasedType);
  state.symbols.typeAliasDefinitions.try_emplace(aliasName, aliasedType);
  return success();
}

ParseResult TopLevelOperationParser::parseFileMetadataDictionary() {
  consumeToken(Token::file_metadata_begin);
  return parseCommaSeparatedListUntil(
      Token::file_metadata_end, [&]() -> ParseResult {
        // Parse the key of the metadata dictionary.
        SMLoc keyLoc = getToken().getLoc();
        StringRef key;
        if (failed(parseOptionalKeyword(&key)))
          return emitError("expected identifier key in file "
                           "metadata dictionary");
        if (parseToken(Token::colon, "expected ':'"))
          return failure();

        // Process the metadata entry.
        if (key == "dialect_resources")
          return parseDialectResourceFileMetadata();
        if (key == "external_resources")
          return parseExternalResourceFileMetadata();
        return emitError(keyLoc, "unknown key '" + key +
                                     "' in file metadata dictionary");
      });
}

ParseResult TopLevelOperationParser::parseResourceFileMetadata(
    function_ref<ParseResult(StringRef, SMLoc)> parseBody) {
  if (parseToken(Token::l_brace, "expected '{'"))
    return failure();

  return parseCommaSeparatedListUntil(Token::r_brace, [&]() -> ParseResult {
    // Parse the top-level name entry.
    SMLoc nameLoc = getToken().getLoc();
    StringRef name;
    if (failed(parseOptionalKeyword(&name)))
      return emitError("expected identifier key for 'resource' entry");

    if (parseToken(Token::colon, "expected ':'") ||
        parseToken(Token::l_brace, "expected '{'"))
      return failure();
    return parseBody(name, nameLoc);
  });
}

ParseResult TopLevelOperationParser::parseDialectResourceFileMetadata() {
  return parseResourceFileMetadata([&](StringRef name,
                                       SMLoc nameLoc) -> ParseResult {
    // Lookup the dialect and check that it can handle a resource entry.
    const auto *handler = config.getDialectInterface(name);
    if (!handler)
      return emitError(nameLoc, "dialect '" + name + "' is unknown");

    return parseCommaSeparatedListUntil(Token::r_brace, [&]() -> ParseResult {
      // Parse the name of the resource entry.
      SMLoc keyLoc = getToken().getLoc();
      std::string key;
      if (failed(parseResourceHandle(handler, key)) ||
          parseToken(Token::colon, "expected ':'"))
        return failure();
      Token valueTok = getToken();
      if (valueTok.is(Token::eof))
        return emitError("expected resource value");
      consumeToken();

      ParsedResourceEntry entry(key, keyLoc, valueTok, *this);
      return handler->parseResource(entry);
    });
  });
}

ParseResult TopLevelOperationParser::parseExternalResourceFileMetadata() {
  return parseResourceFileMetadata([&](StringRef name,
                                       SMLoc nameLoc) -> ParseResult {
    AsmResourceParser *handler = state.config.getResourceParser(name);

    // TODO: Should we require handling external resources in some scenarios?
    if (!handler) {
      emitWarning(getEncodedSourceLocation(nameLoc))
          << "ignoring unknown external resources for '" << name << "'";
    }

    return parseCommaSeparatedListUntil(Token::r_brace, [&]() -> ParseResult {
      // Parse the name of the resource entry.
      SMLoc keyLoc = getToken().getLoc();
      std::string key;
      if (failed(parseOptionalKeywordOrString(&key)))
        return emitError(
            "expected identifier key for 'external_resources' entry");
      if (parseToken(Token::colon, "expected ':'"))
        return failure();
      Token valueTok = getToken();
      if (valueTok.is(Token::eof))
        return emitError("expected resource value");
      consumeToken();

      if (!handler)
        return success();
      ParsedResourceEntry entry(key, keyLoc, valueTok, *this);
      return handler->parseResource(entry);
    });
  });
}

ParseResult TopLevelOperationParser::parse(Block *topLevelBlock) {
  Block parsed;
  OperationParser opParser(state);
  while (true) {
    switch (getToken().getKind()) {
    default:
      // Parse a top-level operation.
      if (opParser.parseOperation(parsed))
        return failure();
      break;

    // If we got to the end of the file, then we're done.
    case Token::eof: {
      if (opParser.finalize())
        return failure();

      while (!parsed.empty()) {
        Instruction *op = &parsed.front();
        op->remove();
        topLevelBlock->push_back(op);
      }
      return success();
    }

    // If we got an error token, then the lexer already emitted an error, just
    // stop.  Someday we could introduce error recovery if there was demand
    // for it.
    case Token::error:
      return failure();

    // Parse a file-level metadata dictionary.
    case Token::file_metadata_begin:
      if (parseFileMetadataDictionary())
        return failure();
      break;

    // Parse an attribute alias.
    case Token::hash_identifier:
      if (parseAttributeAliasDef())
        return failure();
      break;

    // Parse a type alias.
    case Token::exclamation_identifier:
      if (parseTypeAliasDef())
        return failure();
      break;
    }
  }
}

LogicalResult
bir::parseAsmSourceFile(const llvm::SourceMgr &sourceMgr, Block *block,
                        const ParserConfig &config, AsmParserState *asmState,
                        AsmParserCodeCompleteContext *codeCompleteContext) {
  SymbolState aliasState;
  ParserState state(sourceMgr, config, aliasState, asmState,
                    codeCompleteContext);
  return TopLevelOperationParser(state).parse(block);
}

LogicalResult
bir::parseSourceFile(const llvm::SourceMgr &sourceMgr, Block *block,
                     const ParserConfig &config, AsmParserState *asmState,
                     AsmParserCodeCompleteContext *codeCompleteContext) {
  return parseAsmSourceFile(sourceMgr, block, config, asmState,
                            codeCompleteContext);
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

/// An architecture provides types only for its own inputs. Keep the explicit
/// types when the buffer also contains inputs outside that scope.
static bool needsInputTypes(Block &block, const ParserConfig &config) {
  if (!config.hasInputResolver())
    return true;
  for (Instruction &op : block) {
    for (Value operand : op.getOperands())
      if (!operand.getOwner() && !config.lookupInput(operand.getName()))
        return true;
    for (Region &region : op.getRegions())
      for (Block &nested : region)
        if (needsInputTypes(nested, config))
          return true;
  }
  return false;
}

void bir::printAssembly(Block &block, raw_ostream &os, bool generic,
                        const ParserConfig &config,
                        FallbackAsmResourceMap &resources) {
  OpPrintingFlags flags;
  flags.assumeVerified()
      .printGenericOpForm(generic)
      .enableDebugInfo()
      .printInputTypes(!generic && needsInputTypes(block, config));
  AsmState(&block, flags, &resources).print(os);
}

LogicalResult bir::verifyAssemblyRoundtrip(Block &block, raw_ostream &os,
                                           bool generic,
                                           const ParserConfig &config,
                                           FallbackAsmResourceMap &resources) {
  Location loc = UnknownLoc::get(config.getContext());
  DialectRegistry emptyRegistry;
  std::string text;
  llvm::raw_string_ostream printed(text);
  printAssembly(block, printed, generic, config, resources);
  BIRContext freshContext;
  FallbackAsmResourceMap freshResources;
  ParserConfig freshConfig(&freshContext,
                           config.getRegistry() ? *config.getRegistry()
                                                : emptyRegistry,
                           &freshResources);
  freshConfig.allowUnregisteredDialects(config.allowsUnregisteredDialects());
  Block copy;
  if (failed(parseSourceString(text, &copy, freshConfig, "<roundtrip>")))
    return emitError(loc, "failed to parse printed assembly:\n") << text;
  std::string before, after;
  llvm::raw_string_ostream original(before), reparsed(after);
  printAssembly(block, original, true, config, resources);
  printAssembly(copy, reparsed, true, freshConfig, freshResources);
  if (before != after)
    return emitError(loc, "round-trip changed the IR\nbefore:\n")
           << before << "after:\n"
           << after;
  os << text;
  return success();
}
