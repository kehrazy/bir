//===- AttributeParser.cpp - BIR Attribute Parser Implementation ----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "AsmParserImpl.h"
#include "Parser.h"
#include "bir/IR/BuiltinTypes.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/SaveAndRestore.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
using namespace bir::detail;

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
    if (failed(parseName(name)))
      return failure();
    if (consumeIf(Token::equal)) {
      if (failed(parseAttribute(value)))
        return failure();
    } else {
      value = UnitAttr::get(context);
    }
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

ParseResult Parser::parseAttribute(Attribute &attr, Type type) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (getToken().is(Token::string)) {
    std::string value = getToken().getStringValue();
    consumeToken();
    if (!type) {
      type = NoneType::get(context);
      if (consumeIf(Token::colon) && failed(parseType(type)))
        return failure();
    }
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
    attr = parse(asmParser, type);
    return success(bool(attr));
  }
  if (getToken().is(Token::kw_loc))
    return parseLocation(attr);
  if (consumeIf(Token::kw_unit)) {
    attr = UnitAttr::get(context);
    return success();
  }
  if (consumeIf(Token::kw_array))
    return parseArray(attr);
  if (getToken().isNot(Token::integer, Token::floatliteral, Token::minus))
    return emitWrongTokenError("expected attribute value");
  return parseNumber(attr, type);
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
