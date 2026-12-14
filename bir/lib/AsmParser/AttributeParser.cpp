//===- AttributeParser.cpp - BIR Attribute Parser Implementation ----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "Parser.h"
#include "bir/IR/BuiltinTypes.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/DenseSet.h"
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

ParseResult Parser::parseAttributeDict(NamedAttrList &attributes,
                                       bool allowFlagNames) {
  const auto *flags = allowFlagNames ? config.getFlagAssembly() : nullptr;
  SmallVector<Attribute> read, written, undefined;
  bool hasFlags = false;
  bool conditional = false;
  auto parseFlags = [&](llvm::SmallVectorImpl<Attribute> &list) {
    hasFlags = true;
    return parseCommaSeparatedList(Delimiter::Square, [&]() -> ParseResult {
      Attribute bit = flags->lookup(context, getTokenSpelling());
      if (!bit)
        return emitError("unknown flag '") << getTokenSpelling() << "'";
      if (llvm::is_contained(list, bit))
        return emitError("duplicate flag '") << getTokenSpelling() << "'";
      list.push_back(bit);
      consumeToken();
      return success();
    });
  };
  llvm::SmallDenseSet<Attribute> seenKeys;
  auto parseElt = [&]() -> ParseResult {
    bool quoted = getToken().is(Token::string);
    // The name of an attribute can either be a bare identifier, or a string.
    std::optional<StringAttr> nameId;
    if (getToken().is(Token::string))
      nameId = builder.getStringAttr(getToken().getStringValue());
    else if (getToken().isAny(Token::bare_identifier, Token::inttype) ||
             getToken().isKeyword())
      nameId = builder.getStringAttr(getTokenSpelling());
    else
      return emitWrongTokenError("expected attribute name");

    if (nameId->empty())
      return emitError("expected valid attribute name");

    if (!seenKeys.insert(*nameId).second)
      return emitError("duplicate key '")
             << nameId->getValue() << "' in dictionary attribute";
    consumeToken();

    // Try to parse the '=' for the attribute value.
    if (!consumeIf(Token::equal)) {
      // If there is no '=', we treat this as a unit attribute.
      if (flags && !quoted && nameId->getValue() == "conditional")
        conditional = true;
      attributes.append(*nameId, builder.getUnitAttr());
      return success();
    }

    if (flags && !quoted && getToken().is(Token::l_square)) {
      StringRef key = nameId->getValue();
      if (key == "read")
        return parseFlags(read);
      if (key == "written")
        return parseFlags(written);
      if (key == "undefined")
        return parseFlags(undefined);
    }

    Attribute attr;
    if (parseAttribute(attr))
      return failure();
    attributes.append(*nameId, attr);
    return success();
  };

  if (parseCommaSeparatedList(Delimiter::Braces, parseElt,
                              " in attribute dictionary"))
    return failure();
  if (hasFlags) {
    if (attributes.get("flags"))
      return emitError("cannot combine flag lists with a 'flags' attribute");
    if (conditional)
      attributes.erase("conditional");
    attributes.append(
        "flags", flags->build(context, read, written, undefined, conditional));
  }
  return success();
}

ParseResult Parser::parseDictionary(DictionaryAttr &dict) {
  NamedAttrList attrs;
  if (parseAttributeDict(attrs))
    return failure();
  dict = attrs.getDictionary(context);
  return success();
}

ParseResult Parser::parseDenseArrayAttr(Attribute &attr) {
  consumeToken(Token::kw_array);
  if (failed(parseToken(Token::less, "expected '<'")) ||
      parseToken(Token::inttype, "expected integer type"))
    return failure();
  StringRef elementType = getLastToken().getSpelling();
  if (elementType != "i64" && elementType != "i32")
    return emitError(getLastToken().getLoc(), "expected 'i32' or 'i64'");
  bool isI32 = elementType == "i32";
  SmallVector<int64_t> values;
  if (consumeIf(Token::colon)) {
    do {
      bool negative = consumeIf(Token::minus);
      if (getToken().isNot(Token::integer))
        return emitError("expected a signed 64-bit integer");
      auto value = getToken().getUInt64IntegerValue();
      if (!value || *value > uint64_t(INT64_MAX) + negative)
        return emitError("expected a signed 64-bit integer");
      if (isI32 && *value > uint64_t(INT32_MAX) + negative)
        return emitError("expected a signed 32-bit integer");
      consumeToken();
      values.push_back(negative ? -*value : *value);
    } while (consumeIf(Token::comma));
  }
  if (failed(parseToken(Token::greater, "expected '>'")))
    return failure();
  if (isI32)
    attr = builder.getDenseI32ArrayAttr(
        SmallVector<int32_t>(values.begin(), values.end()));
  else
    attr = builder.getDenseI64ArrayAttr(values);
  return success();
}

Attribute Parser::parseAttribute(Type type) {
  if (depth == maxDepth) {
    emitError("exceeded maximum nesting depth");
    return {};
  }
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  switch (getToken().getKind()) {
  // Parse an array attribute.
  case Token::l_square: {
    consumeToken(Token::l_square);
    SmallVector<Attribute, 4> elements;
    auto parseElt = [&]() -> ParseResult {
      elements.push_back(parseAttribute());
      return elements.back() ? success() : failure();
    };

    if (parseCommaSeparatedListUntil(Token::r_square, parseElt))
      return {};
    return builder.getArrayAttr(elements);
  }

  case Token::kw_array: {
    Attribute attr;
    return failed(parseDenseArrayAttr(attr)) ? Attribute() : attr;
  }
  // Parse a dictionary attribute.
  case Token::l_brace: {
    NamedAttrList elements;
    if (parseAttributeDict(elements))
      return {};
    return elements.getDictionary(context);
  }

  // Parse an extended attribute, i.e. alias or dialect attribute.
  case Token::hash_identifier:
    return parseExtendedAttr(type);

  case Token::floatliteral:
  case Token::integer:
  case Token::minus: {
    Attribute attr;
    return failed(parseNumber(attr, type)) ? Attribute() : attr;
  }
  case Token::kw_loc: {
    Attribute attr;
    return failed(parseLocation(attr)) ? Attribute() : attr;
  }
  // Parse a string attribute.
  case Token::string: {
    auto val = getToken().getStringValue();
    consumeToken(Token::string);
    // Parse the optional trailing colon type if one wasn't explicitly provided.
    if (!type && consumeIf(Token::colon) && !(type = parseType()))
      return Attribute();

    return type ? StringAttr::get(val, type) : StringAttr::get(context, val);
  }

  // Parse a symbol reference attribute.
  case Token::at_identifier: {
    // Parse the top-level reference.
    std::string nameStr = getToken().getSymbolReference();
    consumeToken(Token::at_identifier);

    // Parse any nested references.
    std::vector<FlatSymbolRefAttr> nestedRefs;
    while (getToken().is(Token::colon)) {
      // Check for the '::' prefix.
      const char *curPointer = getToken().getLoc().getPointer();
      consumeToken(Token::colon);
      if (!consumeIf(Token::colon)) {
        resetToken(curPointer);
        break;
      }
      // Parse the reference itself.
      auto curLoc = getToken().getLoc();
      if (getToken().isNot(Token::at_identifier)) {
        emitError(curLoc, "expected nested symbol reference identifier");
        return Attribute();
      }

      std::string nameStr = getToken().getSymbolReference();
      consumeToken(Token::at_identifier);
      nestedRefs.push_back(SymbolRefAttr::get(context, nameStr));
    }
    SymbolRefAttr symbolRefAttr =
        SymbolRefAttr::get(context, nameStr, nestedRefs);

    return symbolRefAttr;
  }

  // Parse a 'unit' attribute.
  case Token::kw_unit:
    consumeToken(Token::kw_unit);
    return builder.getUnitAttr();

    // Handle completion of an attribute.
  case Token::code_complete:
    if (getToken().isCodeCompletionFor(Token::hash_identifier))
      return parseExtendedAttr(type);
    return codeCompleteAttribute();

  default:
    // Parse a type attribute. We parse `Optional` here to allow for providing a
    // better error message.
    Type type;
    OptionalParseResult result = parseOptionalType(type);
    if (!result.has_value())
      return emitWrongTokenError("expected attribute value"), Attribute();
    return failed(*result) ? Attribute() : TypeAttr::get(type);
  }
}

/// Parse an optional attribute with the provided type.
OptionalParseResult Parser::parseOptionalAttribute(Attribute &attribute,
                                                   Type type) {
  switch (getToken().getKind()) {
  case Token::at_identifier:
  case Token::floatliteral:
  case Token::integer:
  case Token::hash_identifier:
  case Token::kw_loc:
  case Token::kw_array:
  case Token::kw_unit:
  case Token::l_brace:
  case Token::l_square:
  case Token::minus:
  case Token::string:
    attribute = parseAttribute(type);
    return success(bool(attribute));

  default:
    // Parse an optional type attribute.
    Type type;
    OptionalParseResult result = parseOptionalType(type);
    if (result.has_value() && succeeded(*result))
      attribute = TypeAttr::get(type);
    return result;
  }
}
OptionalParseResult Parser::parseOptionalAttribute(ArrayAttr &attribute,
                                                   Type type) {
  return parseOptionalAttributeWithToken(Token::l_square, attribute, type);
}
OptionalParseResult Parser::parseOptionalAttribute(StringAttr &attribute,
                                                   Type type) {
  return parseOptionalAttributeWithToken(Token::string, attribute, type);
}
OptionalParseResult Parser::parseOptionalAttribute(SymbolRefAttr &result,
                                                   Type type) {
  return parseOptionalAttributeWithToken(Token::at_identifier, result, type);
}
