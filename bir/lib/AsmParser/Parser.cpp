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
#include "bir/IR/InstructionSupport.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Error.h"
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
  LogicalResult parseAttribute(Attribute &attr);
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
  LogicalResult parseString(std::string &value);
  LogicalResult parseName(std::string &name);
  LogicalResult parseNumber(Attribute &attr);
  LogicalResult parseDictionary(DictionaryAttr &dict);
  LogicalResult parseArray(Attribute &attr);
  LogicalResult parseLocation(Attribute &attr);
  LogicalResult parseUInt64(uint64_t &value);

  LogicalResult parseList(StringRef end,
                          llvm::function_ref<LogicalResult()> parseElement) {
    if (consume(end))
      return success();
    do {
      if (failed(parseElement()))
        return failure();
    } while (consume(","));
    return expect(end);
  }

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

//===----------------------------------------------------------------------===//
// Attributes
//===----------------------------------------------------------------------===//

LogicalResult Parser::parseString(std::string &value) {
  if (!input.consume_front("\""))
    return error("expected string");
  while (!input.empty()) {
    if (consume("\""))
      return success();
    if (input.consume_front("\\")) {
      if (input.consume_front("\\")) {
        value.push_back('\\');
        continue;
      }
      if (input.size() < 2 || !llvm::isHexDigit(input[0]) ||
          !llvm::isHexDigit(input[1]))
        return error("expected a backslash or two hexadecimal digits");
      value.push_back(llvm::hexFromNibbles(input[0], input[1]));
      input = input.drop_front(2);
      continue;
    }
    if (!llvm::isPrint(input.front()))
      return error("unescaped byte in string");
    value.push_back(input.front());
    input = input.drop_front();
  }
  return error("unterminated string");
}

LogicalResult Parser::parseName(std::string &name) {
  if (input.starts_with("\""))
    return parseString(name);
  if (input.empty() || !(llvm::isAlpha(input.front()) || input.front() == '_'))
    return error("expected identifier or string");
  StringRef token = input.take_while([](char c) {
    return llvm::isAlnum(c) || c == '_' || c == '$' || c == '.';
  });
  name = token.str();
  input = input.drop_front(token.size());
  skipTrivia();
  return success();
}

LogicalResult Parser::parseNumber(Attribute &attr) {
  StringRef start = input;
  StringRef number = input.take_while([](char c) {
    return llvm::isAlnum(c) || c == '-' || c == '+' || c == '.';
  });
  if (number.empty())
    return error("expected attribute");
  input = input.drop_front(number.size());
  skipTrivia();
  Type type;
  if (failed(expect(":")) || failed(parseType(type)))
    return failure();

  if (auto integer = dyn_cast<IntegerType>(type)) {
    bool negative = number.consume_front("-");
    unsigned radix = number.consume_front("0x") ? 16 : 10;
    APInt bits;
    if (number.getAsInteger(radix, bits))
      return emitError(getLoc(start), "invalid integer literal");
    unsigned width = integer.getWidth();
    if (!bits.isIntN(width) ||
        (negative && bits.getActiveBits() == width && !bits.isPowerOf2()))
      return emitError(getLoc(start))
             << "integer literal out of range for " << type;
    bits = bits.zextOrTrunc(width);
    attr = IntegerAttr::get(integer, negative ? -bits : bits);
    return success();
  }

  auto fp = dyn_cast<FloatType>(type);
  if (!fp)
    return emitError(getLoc(start),
                     "expected an integer or floating-point type");
  if (number.consume_front("0x")) {
    APInt bits;
    if (number.getAsInteger(16, bits) || !bits.isIntN(fp.getWidth()))
      return emitError(getLoc(start), "invalid floating-point bit pattern");
    attr = FloatAttr::get(
        fp, APFloat(fp.getFloatSemantics(), bits.zextOrTrunc(fp.getWidth())));
    return success();
  }
  APFloat value(fp.getFloatSemantics());
  auto status = value.convertFromString(number, APFloat::rmNearestTiesToEven);
  if (!status)
    return emitError(getLoc(start), llvm::toString(status.takeError()));
  if (*status & APFloat::opOverflow)
    return emitError(getLoc(start))
           << "floating-point literal out of range for " << type;
  attr = FloatAttr::get(fp, value);
  return success();
}

LogicalResult Parser::parseDictionary(DictionaryAttr &dict) {
  if (failed(expect("{")))
    return failure();
  NamedAttrList attrs;
  auto parseEntry = [&]() -> LogicalResult {
    std::string name;
    Attribute value;
    if (failed(parseName(name)) || failed(expect("=")) ||
        failed(parseAttribute(value)))
      return failure();
    if (name.empty())
      return error("expected non-empty attribute name");
    attrs.append(name, value);
    return success();
  };
  if (failed(parseList("}", parseEntry)))
    return failure();
  if (auto dup = attrs.findDuplicate())
    return error("duplicate attribute '") << dup->getName().getValue() << "'";
  dict = attrs.getDictionary(context);
  return success();
}

LogicalResult Parser::parseArray(Attribute &attr) {
  if (failed(expect("<")) || failed(expect("i64")))
    return failure();
  SmallVector<int64_t> values;
  if (consume(":")) {
    do {
      int64_t value;
      if (input.consumeInteger(10, value))
        return error("expected a signed 64-bit integer");
      skipTrivia();
      values.push_back(value);
    } while (consume(","));
  }
  if (failed(expect(">")))
    return failure();
  attr = DenseI64ArrayAttr::get(context, values);
  return success();
}

LogicalResult Parser::parseUInt64(uint64_t &value) {
  unsigned radix = input.consume_front("0x") ? 16 : 10;
  if (input.consumeInteger(radix, value))
    return error("expected an unsigned 64-bit integer");
  skipTrivia();
  return success();
}

LogicalResult Parser::parseLocation(Attribute &attr) {
  if (failed(expect("loc")) || failed(expect("(")))
    return failure();
  if (consume("unknown")) {
    attr = UnknownLoc::get(context);
    return expect(")");
  }
  if (failed(expect("bytes")) || failed(expect("<")))
    return failure();

  // An untyped number starts the range. A typed literal is a view attribute.
  StringRef saved = input;
  uint64_t offset, length;
  unsigned radix = input.consume_front("0x") ? 16 : 10;
  bool hasOffset = !input.consumeInteger(radix, offset);
  skipTrivia();
  Attribute rangeView;
  if (!hasOffset || !input.starts_with(",")) {
    input = saved;
    if (failed(parseAttribute(rangeView)) || failed(expect(",")) ||
        failed(parseUInt64(offset)))
      return failure();
  }
  if (failed(expect(",")) || failed(parseUInt64(length)) ||
      failed(expect(">")) || failed(expect(")")))
    return failure();
  attr = ByteRangeLoc::get(context, offset, length, rangeView);
  return success();
}

LogicalResult Parser::parseAttribute(Attribute &attr) {
  if (depth == maxDepth)
    return error("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (input.starts_with("\"")) {
    std::string value;
    if (failed(parseString(value)))
      return failure();
    Type type = NoneType::get(context);
    if (consume(":") && failed(parseType(type)))
      return failure();
    attr = StringAttr::get(value, type);
    return success();
  }
  if (input.starts_with("{")) {
    DictionaryAttr dict;
    if (failed(parseDictionary(dict)))
      return failure();
    attr = dict;
    return success();
  }
  if (input.starts_with("loc"))
    return parseLocation(attr);
  if (consume("array"))
    return parseArray(attr);
  return parseNumber(attr);
}

Attribute bir::parseAttribute(StringRef text, const ParserConfig &config) {
  Parser parser(text, config);
  Attribute attr;
  if (failed(parser.parseAttribute(attr)) || failed(parser.parseEnd()))
    return {};
  return attr;
}
