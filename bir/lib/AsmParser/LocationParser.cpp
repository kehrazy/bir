//===- LocationParser.cpp - Location parser implementation ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "Parser.h"

using namespace bir;
using namespace bir::detail;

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
  LocationAttr loc;
  if (parseLocationInstance(loc) ||
      parseToken(Token::r_paren, "expected ')' in location"))
    return failure();
  attr = loc;
  return success();
}

ParseResult Parser::parseLocationInstance(LocationAttr &loc) {
  // Handle aliases.
  if (getToken().is(Token::hash_identifier)) {
    SMLoc start = getToken().getLoc();
    Attribute locAttr = parseExtendedAttr(Type());
    if (!locAttr)
      return failure();
    if (!(loc = dyn_cast<LocationAttr>(locAttr)))
      return emitError(start) << "expected location, but found '" << locAttr
                              << "'";
    return success();
  }

  if (consumeIf(Token::kw_unknown)) {
    loc = UnknownLoc::get(context);
    return success();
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
      failed(parseToken(Token::greater, "expected '>'")))
    return failure();
  loc = ByteRangeLoc::get(context, offset, length, rangeView);
  return success();
}
