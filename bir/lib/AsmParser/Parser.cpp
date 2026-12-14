//===- Parser.cpp - Generic expression assembly ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Parser/Parser.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/SaveAndRestore.h"

using namespace bir;

namespace {
class Parser {
public:
  Parser(StringRef source, const ParserConfig &config,
         StringRef sourceName = "<string>")
      : context(config.getContext()), source(source), input(source),
        view(StringAttr::get(context, sourceName)) {
    skipTrivia();
  }

  LogicalResult parseType(Type &type);
  LogicalResult parseEnd() {
    if (!input.empty())
      return error("unexpected trailing input");
    return success();
  }

private:
  Location getLoc(StringRef pos) const {
    return ByteRangeLoc::get(context, pos.data() - source.data(), !pos.empty(),
                             view);
  }
  InFlightDiagnostic error(const Twine &message) {
    return emitError(getLoc(input), message);
  }

  void skipTrivia() {
    input = input.ltrim();
    while (input.starts_with("//"))
      input = input.drop_until([](char c) { return c == '\n' || c == '\r'; })
                  .ltrim();
  }
  bool consume(StringRef spelling) {
    if (!input.consume_front(spelling))
      return false;
    skipTrivia();
    return true;
  }
  LogicalResult expect(StringRef spelling) {
    if (consume(spelling))
      return success();
    return error("expected '" + spelling + "'");
  }

  LogicalResult parseVectorType(Type &type);

  BIRContext *context;
  StringRef source;
  StringRef input;
  StringAttr view;
  unsigned depth = 0;
  static constexpr unsigned maxDepth = 256;
};
} // namespace

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

LogicalResult Parser::parseVectorType(Type &type) {
  if (failed(expect("<")))
    return failure();
  SmallVector<int64_t> shape;
  Type element;
  do {
    int64_t size = -1;
    if (consume("?")) {
      if (!input.starts_with("x") && !shape.empty()) {
        element = NoneType::get(context);
        break;
      }
    } else {
      if (input.consumeInteger(10, size) || size <= 0)
        return error("expected a positive vector dimension or '?'");
      skipTrivia();
    }
    shape.push_back(size);
    if (failed(expect("x")))
      return failure();
  } while (!input.empty() &&
           (llvm::isDigit(input.front()) || input.front() == '?'));

  if (!element && failed(parseType(element)))
    return failure();
  if (!isa<IntegerType, FloatType, NoneType>(element))
    return error("expected a numeric vector element type or '?'");
  if (failed(expect(">")))
    return failure();
  type = VectorType::get(shape, element);
  return success();
}

LogicalResult Parser::parseType(Type &type) {
  if (depth == maxDepth)
    return error("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (consume("none")) {
    type = NoneType::get(context);
    return success();
  }
  if (consume("vector"))
    return parseVectorType(type);
  if (consume("ref")) {
    Type element;
    if (failed(expect("<")) || failed(parseType(element)) ||
        failed(expect(">")))
      return failure();
    type = RefType::get(element);
    return success();
  }

  bool integer = input.consume_front("i");
  if (!integer && !input.consume_front("f"))
    return error("expected type");
  unsigned width;
  if (input.consumeInteger(10, width) || !width)
    return error("expected a positive bit width");
  if (integer) {
    if (width >= 1u << 24)
      return error("integer width exceeds 16777215 bits");
    type = IntegerType::get(context, width);
  } else {
    if (width != 16 && width != 32 && width != 64)
      return error("expected f16, f32 or f64");
    type = FloatType::get(context, width);
  }
  skipTrivia();
  return success();
}

Type bir::parseType(StringRef text, const ParserConfig &config) {
  Parser parser(text, config);
  Type type;
  if (failed(parser.parseType(type)) || failed(parser.parseEnd()))
    return {};
  return type;
}
