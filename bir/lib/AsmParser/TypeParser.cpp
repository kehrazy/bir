//===- TypeParser.cpp - BIR Type Parser Implementation --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "Parser.h"
#include "bir/IR/BuiltinTypes.h"
#include "llvm/Support/SaveAndRestore.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
using namespace bir::detail;

/// Optionally parse a type.
OptionalParseResult Parser::parseOptionalType(Type &type) {
  // There are many different starting tokens for a type, check them here.
  switch (getToken().getKind()) {
  case Token::l_paren:
  case Token::kw_vector:
  case Token::kw_ref:
  case Token::inttype:
  case Token::kw_bf16:
  case Token::kw_f4E2M1FN:
  case Token::kw_f6E2M3FN:
  case Token::kw_f6E3M2FN:
  case Token::kw_f8E4M3FN:
  case Token::kw_f8E5M2:
  case Token::kw_f8E5M3FNU:
  case Token::kw_f16:
  case Token::kw_f32:
  case Token::kw_f64:
  case Token::kw_f80:
  case Token::kw_none:
  case Token::exclamation_identifier:
    return failure(!(type = parseType()));

  default:
    return std::nullopt;
  }
}

ParseResult
Parser::parseFunctionResultTypes(llvm::SmallVectorImpl<Type> &elements) {
  if (getToken().is(Token::l_paren))
    return parseTypeListParens(elements);

  return parseType(elements.emplace_back());
}

/// Parse a list of types without an enclosing parenthesis.  The list must have
/// at least one member.
///
///   type-list-no-parens ::=  type (`,` type)*
///
ParseResult
Parser::parseTypeListNoParens(llvm::SmallVectorImpl<Type> &elements) {
  auto parseElt = [&]() -> ParseResult {
    return parseType(elements.emplace_back());
  };

  return parseCommaSeparatedList(parseElt);
}

ParseResult Parser::parseTypeListParens(llvm::SmallVectorImpl<Type> &types) {
  if (failed(parseToken(Token::l_paren, "expected '('")))
    return failure();
  return parseCommaSeparatedListUntil(
      Token::r_paren, [&] { return parseType(types.emplace_back()); });
}

/// Parse a dimension list of a shaped type.  This populates the
/// dimension list, using VectorType::kDynamic for the `?` dimensions if
/// `allowDynamic` is set and errors out on `?` otherwise. Parsing the trailing
/// `x` is configurable.
///
///   dimension-list ::= eps | dimension (`x` dimension)*
///   dimension-list-with-trailing-x ::= (dimension `x`)*
///   dimension ::= `?` | decimal-literal
///
/// When `allowDynamic` is not set, this is used to parse:
///
///   static-dimension-list ::= eps | decimal-literal (`x` decimal-literal)*
///   static-dimension-list-with-trailing-x ::= (dimension `x`)*
ParseResult
Parser::parseDimensionListRanked(llvm::SmallVectorImpl<int64_t> &dimensions,
                                 bool allowDynamic, bool withTrailingX) {
  auto parseDim = [&]() -> LogicalResult {
    auto loc = getToken().getLoc();
    if (consumeIf(Token::question)) {
      if (!allowDynamic)
        return emitError(loc, "expected static shape");
      dimensions.push_back(VectorType::kDynamic);
    } else {
      int64_t value;
      if (failed(parseIntegerInDimensionList(value)))
        return failure();
      dimensions.push_back(value);
    }
    return success();
  };

  if (withTrailingX) {
    while (getToken().isAny(Token::integer, Token::question)) {
      if (failed(parseDim()) || failed(parseXInDimensionList()))
        return failure();
    }
    return success();
  }

  if (getToken().isAny(Token::integer, Token::question)) {
    if (failed(parseDim()))
      return failure();
    while (getToken().is(Token::bare_identifier) &&
           getTokenSpelling()[0] == 'x') {
      if (failed(parseXInDimensionList()) || failed(parseDim()))
        return failure();
    }
  }
  return success();
}

ParseResult Parser::parseIntegerInDimensionList(int64_t &value) {
  if (!getToken().is(Token::integer))
    return emitError("expected dimension");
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
    int64_t size = VectorType::kDynamic;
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

  if (!element && getTokenSpelling() == "f") {
    consumeToken();
    if (failed(parseToken(Token::question, "expected '?' after 'f'")))
      return failure();
    element = DynamicFloatType::get(context);
  } else if (!element && failed(parseType(element))) {
    return failure();
  }
  if (!isa<IntegerType, FloatType, DynamicFloatType, NoneType>(element))
    return emitError("expected a numeric vector element type or '?'");
  if (failed(parseToken(Token::greater, "expected '>'")))
    return failure();
  type = VectorType::get(shape, element);
  return success();
}

/// Parse a function type.
///
///   function-type ::= type-list-parens `->` function-result-type
///
Type Parser::parseFunctionType() {
  assert(getToken().is(Token::l_paren));

  SmallVector<Type, 4> arguments, results;
  if (parseTypeListParens(arguments) ||
      parseToken(Token::arrow, "expected '->' in function type") ||
      parseFunctionResultTypes(results))
    return {};

  return builder.getFunctionType(arguments, results);
}

ParseResult Parser::parseType(Type &type) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (getToken().is(Token::l_paren)) {
    type = parseFunctionType();
    return success(bool(type));
  }
  if (getToken().isCodeCompletion() &&
      !getToken().isCodeCompletionFor(Token::exclamation_identifier)) {
    type = codeCompleteType();
    return failure();
  }
  if (getToken().isOrIsCodeCompletionFor(Token::exclamation_identifier)) {
    type = parseExtendedType();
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
    if (!width || !*width)
      return emitError("expected a positive bit width");
    if (getToken().getIntTypeSignedness())
      return emitError("expected a signless integer type");
    if (*width >= 1u << 24)
      return emitError("integer width exceeds 16777215 bits");
    type = IntegerType::get(context, *width);
  } else if (getToken().is(Token::kw_bf16)) {
    type = FloatType::getBF16(context);
  } else if (getToken().is(Token::kw_f4E2M1FN)) {
    type = FloatType::getF4E2M1FN(context);
  } else if (getToken().is(Token::kw_f6E2M3FN)) {
    type = FloatType::getF6E2M3FN(context);
  } else if (getToken().is(Token::kw_f6E3M2FN)) {
    type = FloatType::getF6E3M2FN(context);
  } else if (getToken().is(Token::kw_f8E4M3FN)) {
    type = FloatType::getF8E4M3FN(context);
  } else if (getToken().is(Token::kw_f8E5M2)) {
    type = FloatType::getF8E5M2(context);
  } else if (getToken().is(Token::kw_f8E5M3FNU)) {
    type = FloatType::getF8E5M3FNU(context);
  } else if (getToken().is(Token::kw_f16)) {
    type = FloatType::get(context, 16);
  } else if (getToken().is(Token::kw_f32)) {
    type = FloatType::get(context, 32);
  } else if (getToken().is(Token::kw_f64)) {
    type = FloatType::get(context, 64);
  } else if (getToken().is(Token::kw_f80)) {
    type = FloatType::get(context, 80);
  } else {
    return emitError("expected type");
  }
  consumeToken();
  return success();
}
