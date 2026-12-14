//===- Parser.cpp - Generic expression assembly ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Parser/Parser.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Diagnostics.h"
#include "bir/IR/Verifier.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/SaveAndRestore.h"

using namespace bir;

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
      infixOperators.push_back(name);
}

namespace {
class Parser final : public OpAsmParser {
public:
  Parser(StringRef source, const ParserConfig &config,
         StringRef sourceName = "<string>")
      : config(config), context(config.getContext()), source(source),
        input(source), view(StringAttr::get(context, sourceName)) {
    skipTrivia();
  }

  LogicalResult parseBlock(Block &block);
  BIRContext *getContext() const override { return context; }
  LogicalResult parseKeyword(StringRef keyword) override {
    return expect(keyword);
  }
  bool parseOptionalKeyword(StringRef keyword) override {
    return consume(keyword);
  }
  LogicalResult parseType(Type &type) override;
  LogicalResult parseAttribute(Attribute &attr) override;
  LogicalResult parseEnd() {
    if (!input.empty())
      return emitError("unexpected trailing input");
    return success();
  }

private:
  Location getLoc(StringRef pos) const {
    return ByteRangeLoc::get(context, pos.data() - source.data(), !pos.empty(),
                             view);
  }
  InFlightDiagnostic emitError(const Twine &message) override {
    return bir::emitError(getLoc(input), message);
  }

  void skipTrivia() {
    StringRef start = input;
    input = input.ltrim();
    while (input.starts_with("//"))
      input = input.drop_until([](char c) { return c == '\n' || c == '\r'; })
                  .ltrim();
    lineBreak =
        start.take_front(start.size() - input.size()).find_first_of("\r\n") !=
        StringRef::npos;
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
    return emitError("expected '" + spelling + "'");
  }

  LogicalResult parseVectorType(Type &type);
  LogicalResult parseString(std::string &value);
  LogicalResult parseName(std::string &name);
  LogicalResult parseNumber(Attribute &attr, Type type = {},
                            Type *resultType = nullptr);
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

  struct Operand {
    StringRef start;
    std::string name;
    Value value;
  };

  LogicalResult parseTypeList(llvm::SmallVectorImpl<Type> &types);
  LogicalResult parseOperand(Block &block, Operand &operand);
  LogicalResult resolveOperands(InstructionState &state,
                                ArrayRef<Operand> operands);
  LogicalResult parseRegion(Region &region) override;
  LogicalResult parseOperand(Value &value, Type expected) override {
    return parseExpression(*currentBlock, value, expected);
  }
  LogicalResult
  parseOperandList(llvm::SmallVectorImpl<Value> &operands) override {
    if (input.starts_with(")"))
      return success();
    do {
      if (failed(parseExpression(*currentBlock, operands.emplace_back())))
        return failure();
    } while (consume(","));
    return success();
  }
  bool isEndOfStatement() const override {
    return input.empty() || input.starts_with("}") ||
           input.starts_with("^bb") || input.starts_with("{") ||
           input.starts_with("loc(") || lineBreak;
  }
  Type getExpectedType() const override { return expectedType; }
  LogicalResult parseCustomOperation(Block &block, InstructionState &state,
                                     Instruction *&op, Type expected = {});
  LogicalResult parseResult(Instruction *op, StringRef start, Value &result);
  LogicalResult parseExpression(Block &block, Value &value, Type expected = {},
                                unsigned minPrecedence = 0);
  LogicalResult parsePrimary(Block &block, Value &value, Type expected);
  LogicalResult parseStatement(Block &block, Instruction *&op);
  LogicalResult parseStatementImpl(Block &block, Instruction *&op);
  LogicalResult parseSuffix(Instruction *op);
  Instruction *create(Block &block, InstructionState &state);
  LogicalResult parseOperation(Block &block, Instruction *&op);
  LogicalResult parseOperation(Block &block, StringRef start, StringRef name,
                               Instruction *&op);

  Block *currentBlock = nullptr;
  Type expectedType;
  bool lineBreak = false;
  const ParserConfig &config;
  llvm::StringMap<Value> inputs;
  SmallVector<std::pair<Instruction *, Location>> locations;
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
        return emitError("expected a positive vector dimension or '?'");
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
    return emitError("expected a numeric vector element type or '?'");
  if (failed(expect(">")))
    return failure();
  type = VectorType::get(shape, element);
  return success();
}

LogicalResult Parser::parseType(Type &type) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (consume("!")) {
    std::string name;
    if (failed(parseName(name)))
      return failure();
    auto parse = config.getRegistry()
                     ? config.getRegistry()->getTypeParser(name)
                     : nullptr;
    if (!parse)
      return emitError("unknown type '!") << name << "'";
    type = parse(*this);
    return success(bool(type));
  }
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
    return emitError("expected type");
  unsigned width;
  if (input.consumeInteger(10, width) || !width)
    return emitError("expected a positive bit width");
  if (integer) {
    if (width >= 1u << 24)
      return emitError("integer width exceeds 16777215 bits");
    type = IntegerType::get(context, width);
  } else {
    if (width != 16 && width != 32 && width != 64)
      return emitError("expected f16, f32 or f64");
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
    return emitError("expected string");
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
        return emitError("expected a backslash or two hexadecimal digits");
      value.push_back(llvm::hexFromNibbles(input[0], input[1]));
      input = input.drop_front(2);
      continue;
    }
    if (!llvm::isPrint(input.front()))
      return emitError("unescaped byte in string");
    value.push_back(input.front());
    input = input.drop_front();
  }
  return emitError("unterminated string");
}

LogicalResult Parser::parseName(std::string &name) {
  if (input.starts_with("\""))
    return parseString(name);
  if (input.empty() || !(llvm::isAlpha(input.front()) || input.front() == '_'))
    return emitError("expected identifier or string");
  StringRef token = input.take_while([](char c) {
    return llvm::isAlnum(c) || c == '_' || c == '$' || c == '.';
  });
  name = token.str();
  input = input.drop_front(token.size());
  skipTrivia();
  return success();
}

LogicalResult Parser::parseNumber(Attribute &attr, Type type,
                                  Type *resultType) {
  StringRef start = input;
  input.consume_front("-");
  if (input.consume_front("0x")) {
    input = input.drop_while(llvm::isHexDigit);
  } else {
    input = input.drop_while(llvm::isDigit);
    if (input.consume_front("."))
      input = input.drop_while(llvm::isDigit);
    if (input.consume_front("e") || input.consume_front("E")) {
      if (!input.consume_front("+"))
        input.consume_front("-");
      input = input.drop_while(llvm::isDigit);
    }
  }
  StringRef number = start.take_front(start.size() - input.size());
  if (number.empty())
    return emitError("expected numeric literal");
  skipTrivia();
  if (consume(":")) {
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
    bool negative = number.consume_front("-");
    unsigned radix = number.consume_front("0x") ? 16 : 10;
    APInt bits;
    if (number.getAsInteger(radix, bits))
      return bir::emitError(getLoc(start), "invalid integer literal");
    unsigned width = integer.getWidth();
    if (!bits.isIntN(width) ||
        (negative && bits.getActiveBits() == width && !bits.isPowerOf2()))
      return bir::emitError(getLoc(start))
             << "integer literal out of range for " << type;
    bits = bits.zextOrTrunc(width);
    attr = IntegerAttr::get(integer, negative ? -bits : bits);
    return success();
  }

  auto fp = dyn_cast<FloatType>(type);
  if (!fp)
    return bir::emitError(getLoc(start),
                          "expected an integer or floating-point type");
  if (number.consume_front("0x")) {
    APInt bits;
    if (number.getAsInteger(16, bits) || !bits.isIntN(fp.getWidth()))
      return bir::emitError(getLoc(start),
                            "invalid floating-point bit pattern");
    attr = FloatAttr::get(
        fp, APFloat(fp.getFloatSemantics(), bits.zextOrTrunc(fp.getWidth())));
    return success();
  }
  APFloat value(fp.getFloatSemantics());
  auto status = value.convertFromString(number, APFloat::rmNearestTiesToEven);
  if (!status)
    return bir::emitError(getLoc(start), llvm::toString(status.takeError()));
  if (*status & APFloat::opOverflow)
    return bir::emitError(getLoc(start))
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
      return emitError("expected non-empty attribute name");
    attrs.append(name, value);
    return success();
  };
  if (failed(parseList("}", parseEntry)))
    return failure();
  if (auto dup = attrs.findDuplicate())
    return emitError("duplicate attribute '")
           << dup->getName().getValue() << "'";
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
        return emitError("expected a signed 64-bit integer");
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
    return emitError("expected an unsigned 64-bit integer");
  skipTrivia();
  return success();
}

LogicalResult Parser::parseLocation(Attribute &attr) {
  if (failed(expect("loc")) || failed(expect("(")))
    return failure();
  if (input.starts_with("#")) {
    if (failed(parseAttribute(attr)))
      return failure();
    if (!isa<LocationAttr>(attr))
      return emitError("expected a location attribute");
    return expect(")");
  }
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
    return emitError("exceeded maximum nesting depth");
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
  if (consume("#")) {
    std::string name;
    if (failed(parseName(name)))
      return failure();
    auto parse = config.getRegistry()
                     ? config.getRegistry()->getAttributeParser(name)
                     : nullptr;
    if (!parse)
      return emitError("unknown attribute '#") << name << "'";
    attr = parse(*this);
    return success(bool(attr));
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

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

LogicalResult Parser::parseTypeList(llvm::SmallVectorImpl<Type> &types) {
  if (failed(expect("(")))
    return failure();
  return parseList(")", [&] { return parseType(types.emplace_back()); });
}

LogicalResult Parser::parseOperand(Block &block, Operand &operand) {
  operand.start = input;
  bool quoted = input.starts_with("\"");
  if (failed(parseName(operand.name)))
    return failure();
  if (!quoted || !input.starts_with("("))
    return success();

  Instruction *owner;
  if (failed(parseOperation(block, operand.start, operand.name, owner)))
    return failure();
  return parseResult(owner, operand.start, operand.value);
}

LogicalResult Parser::parseResult(Instruction *owner, StringRef start,
                                  Value &result) {
  unsigned index = 0;
  if (consume("#")) {
    if (input.consumeInteger(10, index))
      return emitError("expected result number");
    skipTrivia();
  } else if (owner->getNumResults() > 1) {
    return emitError("expected '#<index>' to select a result");
  }
  if (index >= owner->getNumResults())
    return bir::emitError(getLoc(start))
           << "result #" << index << " out of range for '" << owner->getName()
           << "'";
  result = owner->getResult(index);
  return success();
}

LogicalResult Parser::resolveOperands(InstructionState &state,
                                      ArrayRef<Operand> operands) {
  SmallVector<Type> types;
  if (failed(parseTypeList(types)))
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
      return bir::emitError(getLoc(operand.start))
             << "operand has type " << value.getType() << ", expected " << type;
    state.operands.push_back(value);
  }
  return success();
}

LogicalResult Parser::parseRegion(Region &region) {
  if (failed(expect("{")))
    return failure();
  if (consume("}"))
    return success();

  unsigned blockNumber = 0;
  do {
    if (consume("^bb")) {
      unsigned number;
      if (input.consumeInteger(10, number) || number != blockNumber)
        return emitError("expected block number ") << blockNumber;
      skipTrivia();
      if (failed(expect(":")))
        return failure();
    }
    Block &block = region.emplaceBlock();
    ++blockNumber;
    while (!input.starts_with("^bb") && !input.starts_with("}")) {
      Instruction *op;
      if (failed(parseStatement(block, op)))
        return failure();
    }
  } while (!consume("}"));
  return success();
}

LogicalResult Parser::parseOperation(Block &block, Instruction *&op) {
  StringRef start = input;
  std::string name;
  if (failed(parseString(name)))
    return failure();
  return parseOperation(block, start, name, op);
}

LogicalResult Parser::parseOperation(Block &block, StringRef start,
                                     StringRef name, Instruction *&op) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (name.empty())
    return bir::emitError(getLoc(start), "expected non-empty operation name");
  InstructionState state(getLoc(start), name);
  if (!state.name.isRegistered() && !config.allowsUnregisteredDialects())
    return bir::emitError(state.location)
           << "unregistered operation '" << name << "'";

  SmallVector<Operand, 2> operands;
  if (failed(expect("(")) || failed(parseList(")", [&] {
        return parseOperand(block, operands.emplace_back());
      })))
    return failure();

  DictionaryAttr properties;
  if (consume("<")) {
    if (failed(parseDictionary(properties)) || failed(expect(">")))
      return failure();
  }
  if (consume("(")) {
    do {
      if (failed(parseRegion(*state.addRegion())))
        return failure();
    } while (consume(","));
    if (failed(expect(")")))
      return failure();
  }
  if (input.starts_with("{")) {
    DictionaryAttr attrs;
    if (failed(parseDictionary(attrs)))
      return failure();
    state.addAttributes(attrs.getValue());
  }
  if (failed(expect(":")) || failed(resolveOperands(state, operands)) ||
      failed(expect("->")))
    return failure();
  if (input.starts_with("(")) {
    if (failed(parseTypeList(state.types)))
      return failure();
  } else if (failed(parseType(state.types.emplace_back()))) {
    return failure();
  }

  Attribute loc = UnknownLoc::get(context);
  if (input.starts_with("loc") && failed(parseLocation(loc)))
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

LogicalResult Parser::parseCustomOperation(Block &block,
                                           InstructionState &state,
                                           Instruction *&op, Type expected) {
  llvm::SaveAndRestore<Block *> insertion(currentBlock, &block);
  llvm::SaveAndRestore<Type> guard(expectedType, expected);
  auto parse = state.name.getParseAssemblyFn();
  if (parse) {
    if (failed(parse(*this, state)))
      return failure();
  } else {
    if (!state.name.isRegistered() && !config.allowsUnregisteredDialects())
      return bir::emitError(state.location)
             << "unregistered operation '" << state.name << "'";
    if (failed(parseLParen()) || failed(parseOperandList(state.operands)) ||
        failed(parseRParen()))
      return failure();
    if (consume(":")) {
      if (input.starts_with("(")) {
        if (failed(parseTypeList(state.types)))
          return failure();
      } else if (failed(parseType(state.types.emplace_back()))) {
        return failure();
      }
    } else if (!state.name.hasTrait<OpTrait::ZeroResults>()) {
      if (state.name.hasTrait<OpTrait::SameOperandsAndResultType>() &&
          !state.operands.empty())
        expected = state.operands.front().getType();
      if (!expected)
        return emitError("expected result type");
      state.types.push_back(expected);
    }
  }
  op = create(block, state);
  return success(op != nullptr);
}

LogicalResult Parser::parsePrimary(Block &block, Value &value, Type expected) {
  StringRef start = input;
  if (consume("(")) {
    if (failed(parseExpression(block, value, expected)))
      return failure();
    if (value.getOwner() && failed(parseSuffix(value.getOwner())))
      return failure();
    return expect(")");
  }
  if (consume("[")) {
    Value address;
    Type element;
    if (failed(parseExpression(block, address)) || failed(expect("]")) ||
        failed(expect(":")) || failed(parseType(element)))
      return failure();
    InstructionState state(getLoc(start), InstructionName::get<Deref>(context));
    state.operands.push_back(address);
    state.types.push_back(RefType::get(element));
    value = create(block, state)->getResult(0);
    return success();
  }
  if (input.empty())
    return emitError("expected expression");
  if (llvm::isDigit(input.front()) || input.front() == '-') {
    Attribute attr;
    Type type;
    if (failed(parseNumber(attr, expected, &type)))
      return failure();
    InstructionState state(getLoc(start),
                           InstructionName::get<Constant>(context));
    state.getOrAddProperties<Constant::Properties>().setValue(attr);
    state.types.push_back(type);
    value = create(block, state)->getResult(0);
    return success();
  }
  if (consume("?")) {
    if (consume(":") && failed(parseType(expected)))
      return failure();
    if (!expected)
      return emitError("expected a type for '?'");
    InstructionState state(getLoc(start),
                           InstructionName::get<Unknown>(context));
    state.types.push_back(expected);
    value = create(block, state)->getResult(0);
    return success();
  }

  Operand operand;
  if (failed(parseOperand(block, operand)))
    return failure();
  if (operand.value) {
    value = operand.value;
    return success();
  }
  if (operand.name == Load::getOperationName() && consume("(")) {
    Value source;
    if (failed(parseExpression(block, source)) || failed(expect(")")))
      return failure();
    InstructionState state(getLoc(start), InstructionName::get<Load>(context));
    state.operands.push_back(source);
    state.types.push_back(getElementTypeOrSelf(source.getType()));
    value = create(block, state)->getResult(0);
    return success();
  }
  if (input.starts_with("(")) {
    InstructionState state(getLoc(start), operand.name);
    Instruction *owner;
    if (failed(parseCustomOperation(block, state, owner, expected)))
      return failure();
    return parseResult(owner, start, value);
  }
  Type type;
  if (consume(":") && failed(parseType(type)))
    return failure();
  Value &binding = inputs[operand.name];
  if (!binding)
    binding = config.lookupInput(operand.name);
  if (!binding && type)
    binding = Value::createInput(operand.name, type);
  if (!binding)
    return bir::emitError(getLoc(start))
           << "unknown input '" << operand.name << "'";
  if (type && type != binding.getType())
    return bir::emitError(getLoc(start))
           << "input '" << operand.name << "' has type " << binding.getType()
           << ", expected " << type;
  value = binding;
  return success();
}

LogicalResult Parser::parseExpression(Block &block, Value &value, Type expected,
                                      unsigned minPrecedence) {
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);
  if (failed(parsePrimary(block, value, expected)))
    return failure();

  while (true) {
    // Match the longest operator first, e.g. '<<' before '<'.
    std::optional<InstructionName> op;
    StringRef symbol;
    for (InstructionName candidate : config.getInfixOperators()) {
      StringRef spelling = OpAsmOpInterface::getAsmOperator(candidate);
      if (spelling.size() > symbol.size() && input.starts_with(spelling)) {
        symbol = spelling;
        op = candidate;
      }
    }
    if (!op || OpAsmOpInterface::getAsmPrecedence(*op) < minPrecedence)
      return success();
    unsigned precedence = OpAsmOpInterface::getAsmPrecedence(*op);
    InstructionState state(getLoc(input), *op);
    consume(symbol);
    Value rhs;
    if (failed(parseExpression(block, rhs, value.getType(), precedence + 1)))
      return failure();
    state.addOperands({value, rhs});
    state.types.push_back(
        OpAsmOpInterface::getAsmResultType(*op, value.getType()));
    value = create(block, state)->getResult(0);
  }
}

LogicalResult Parser::parseSuffix(Instruction *op) {
  if (input.starts_with("{")) {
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
  if (input.starts_with("loc(")) {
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

LogicalResult Parser::parseStatement(Block &block, Instruction *&op) {
  if (failed(parseStatementImpl(block, op)))
    return failure();
  return parseSuffix(op);
}

LogicalResult Parser::parseStatementImpl(Block &block, Instruction *&op) {
  StringRef start = input;
  if (input.starts_with("\""))
    return parseOperation(block, op);
  if (depth == maxDepth)
    return emitError("exceeded maximum nesting depth");
  llvm::SaveAndRestore<unsigned> guard(depth, depth + 1);

  if (!input.empty() && llvm::isAlpha(input.front())) {
    std::string name;
    if (failed(parseName(name)))
      return failure();
    if (name == Nop::getOperationName()) {
      InstructionState state(getLoc(start), InstructionName::get<Nop>(context));
      op = create(block, state);
      return success();
    }
    InstructionName opName(name, context);
    if ((opName.getParseAssemblyFn() && !input.starts_with("(")) ||
        (input.starts_with("(") && !opName.hasTrait<OpTrait::OneResult>())) {
      InstructionState state(getLoc(start), opName);
      return parseCustomOperation(block, state, op);
    }
    if (input.starts_with("{") && config.allowsUnregisteredDialects()) {
      InstructionState state(getLoc(start), name);
      if (failed(parseRegion(*state.addRegion())))
        return failure();
      op = create(block, state);
      return success(op != nullptr);
    }
    input = start;
  }

  Value lhs;
  if (failed(parseExpression(block, lhs)))
    return failure();
  if (consume("=")) {
    Value rhs;
    if (failed(
            parseExpression(block, rhs, getElementTypeOrSelf(lhs.getType()))))
      return failure();
    InstructionState state(getLoc(start), InstructionName::get<Store>(context));
    state.addOperands({lhs, rhs});
    op = create(block, state);
    return success();
  }
  op = lhs.getOwner();
  if (!op)
    return emitError("expected '=' or an expression");
  return success();
}

LogicalResult Parser::parseBlock(Block &block) {
  while (!input.empty()) {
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

LogicalResult bir::parseSourceString(StringRef source, Block *block,
                                     const ParserConfig &config,
                                     StringRef sourceName) {
  Block parsed;
  if (failed(Parser(source, config, sourceName).parseBlock(parsed)))
    return failure();
  while (!parsed.empty()) {
    Instruction *op = &parsed.front();
    op->remove();
    block->push_back(op);
  }
  return success();
}
