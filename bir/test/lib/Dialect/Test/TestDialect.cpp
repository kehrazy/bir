//===- TestDialect.cpp - Test dialect -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/DialectRegistry.h"
#include "bir/IR/DialectResourceBlobManager.h"
#include "llvm/ADT/Sequence.h"
#include "llvm/Support/Base64.h"

namespace test {
class TestOpAsmDialectInterface;
using TestDialectResourceBlobHandle =
    bir::DialectResourceBlobHandle<TestOpAsmDialectInterface>;
} // namespace test

#include "TestEnums.h.inc"
#define GET_TYPEDEF_CLASSES
#include "TestTypes.h.inc"
#define GET_ATTRDEF_CLASSES
#include "TestAttributes.h.inc"
#define GET_OP_CLASSES
#include "TestOps.h.inc"

using namespace bir;

static ParseResult parseOptionalLoc(OpAsmParser &p, Attribute &loc) {
  std::optional<Location> result;
  SMLoc sourceLoc = p.getCurrentLocation();
  if (p.parseOptionalLocationSpecifier(result))
    return failure();
  if (result)
    loc = *result;
  else
    loc = p.getEncodedSourceLoc(sourceLoc);
  return success();
}

static void printOptionalLoc(OpAsmPrinter &p, Instruction *op, Attribute loc) {
  p.printOptionalLocationSpecifier(cast<LocationAttr>(loc));
}

static ParseResult parseCustomDirectiveRegions(
    OpAsmParser &parser, Region &region,
    llvm::SmallVectorImpl<std::unique_ptr<Region>> &varRegions) {
  if (parser.parseRegion(region))
    return failure();
  while (succeeded(parser.parseOptionalComma())) {
    auto other = std::make_unique<Region>();
    if (parser.parseRegion(*other))
      return failure();
    varRegions.push_back(std::move(other));
  }
  return success();
}

static void printCustomDirectiveRegions(OpAsmPrinter &printer, Instruction *,
                                        Region &region,
                                        MutableArrayRef<Region> varRegions) {
  printer.printRegion(region);
  for (Region &other : varRegions) {
    printer << ", ";
    printer.printRegion(other);
  }
}

static ParseResult
parseCustomDirectiveResults(OpAsmParser &parser, Type &first, Type &optional,
                            llvm::SmallVectorImpl<Type> &rest) {
  if (parser.parseColonType(first))
    return failure();
  if (succeeded(parser.parseOptionalComma()) && parser.parseType(optional))
    return failure();
  return parser.parseArrowTypeList(rest);
}

template <typename TypeRange>
static void printCustomDirectiveResults(OpAsmPrinter &printer, Instruction *,
                                        Type first, Type optional,
                                        TypeRange rest) {
  printer << ": " << first;
  if (optional)
    printer << ", " << optional;
  printer.printArrowTypeList(rest);
}

static ParseResult parseCustomDirectiveWithTypeRefs(OpAsmParser &parser,
                                                    Type first, Type optional,
                                                    ArrayRef<Type> rest) {
  if (parser.parseKeyword("type_refs_capture"))
    return failure();
  Type firstCopy, optionalCopy;
  SmallVector<Type> restCopy;
  if (parseCustomDirectiveResults(parser, firstCopy, optionalCopy, restCopy))
    return failure();
  if (first != firstCopy || optional != optionalCopy ||
      !llvm::equal(rest, restCopy))
    return parser.emitError(parser.getNameLoc(), "mismatched type references");
  return success();
}

template <typename TypeRange>
static void printCustomDirectiveWithTypeRefs(OpAsmPrinter &printer,
                                             Instruction *op, Type first,
                                             Type optional, TypeRange rest) {
  printer << "type_refs_capture ";
  printCustomDirectiveResults(printer, op, first, optional, rest);
}

static ParseResult parseOperandLists(
    OpAsmParser &parser,
    llvm::SmallVectorImpl<OpAsmParser::UnresolvedOperand> &args,
    llvm::SmallVectorImpl<OpAsmParser::UnresolvedOperand> &indices,
    llvm::SmallVectorImpl<OpAsmParser::UnresolvedOperand> &params,
    llvm::SmallVectorImpl<OpAsmParser::UnresolvedOperand> &captures) {
  using Delimiter = OpAsmParser::Delimiter;
  return failure(
      parser.parseOperandList(args, Delimiter::OptionalParen) ||
      parser.parseOperandList(indices, Delimiter::OptionalSquare) ||
      parser.parseOperandList(params, Delimiter::OptionalLessGreater) ||
      parser.parseOperandList(captures, Delimiter::OptionalBraces));
}

static void printOperandLists(OpAsmPrinter &printer, Instruction *,
                              OperandRange args, OperandRange indices,
                              OperandRange params, OperandRange captures) {
  auto printList = [&](OperandRange values, char open, char close) {
    printer << open;
    printer.printOperands(values, /*printType=*/false);
    printer << close;
  };
  printList(args, '(', ')');
  printList(indices, '[', ']');
  printList(params, '<', '>');
  printList(captures, '{', '}');
}

static ParseResult parseCustomDirectiveAttributes(OpAsmParser &parser,
                                                  IntegerAttr &attr,
                                                  IntegerAttr &optAttr) {
  if (parser.parseAttribute(attr))
    return failure();
  if (succeeded(parser.parseOptionalComma())) {
    if (parser.parseAttribute(optAttr))
      return failure();
  }
  return success();
}

static ParseResult parseCustomDirectiveOptionalOperandRef(
    OpAsmParser &parser,
    std::optional<OpAsmParser::UnresolvedOperand> &optOperand) {
  int64_t operandCount = 0;
  if (parser.parseInteger(operandCount))
    return failure();
  bool expectedOptionalOperand = operandCount == 0;
  return success(expectedOptionalOperand != optOperand.has_value());
}

static void printCustomDirectiveAttributes(OpAsmPrinter &printer, Instruction *,
                                           Attribute attribute,
                                           Attribute optAttribute) {
  printer << attribute;
  if (optAttribute)
    printer << ", " << optAttribute;
}

static void printCustomDirectiveOptionalOperandRef(OpAsmPrinter &printer,
                                                   Instruction *op,
                                                   Value optOperand) {
  printer << (optOperand ? "1" : "0");
}

static OptionalParseResult parseOptionalCustomParser(AsmParser &p,
                                                     IntegerAttr &result) {
  if (succeeded(p.parseOptionalKeyword("foo")))
    return p.parseAttribute(result);
  return {};
}

static void printOptionalCustomParser(AsmPrinter &p, Instruction *,
                                      IntegerAttr result) {
  p << "foo ";
  p.printAttribute(result);
}

static ParseResult parseCustomTypeA(AsmParser &parser, int &aResult) {
  return parser.parseInteger(aResult);
}

static void printCustomTypeA(AsmPrinter &printer, int a) { printer << a; }

static ParseResult parseCustomTypeB(AsmParser &parser, int a,
                                    std::optional<int> &bResult) {
  if (a < 0)
    return success();
  for (int i : llvm::seq(0, a))
    if (failed(parser.parseInteger(i)))
      return failure();
  bResult.emplace(0);
  return parser.parseInteger(*bResult);
}

static void printCustomTypeB(AsmPrinter &printer, int a, std::optional<int> b) {
  if (a < 0)
    return;
  printer << ' ';
  for (int i : llvm::seq(0, a))
    printer << i << ' ';
  printer << *b;
}

static void printCustomFloatAttr(AsmPrinter &p, StringAttr typeStrAttr,
                                 APFloat value) {
  p << typeStrAttr << " : " << value;
}

static ParseResult parseCustomFloatAttr(AsmParser &p, StringAttr &typeStrAttr,
                                        FailureOr<APFloat> &value) {

  std::string str;
  if (p.parseString(&str))
    return failure();

  typeStrAttr = StringAttr::get(p.getContext(), str);

  if (p.parseColon())
    return failure();

  const llvm::fltSemantics *semantics;
  if (str == "float")
    semantics = &llvm::APFloat::IEEEsingle();
  else if (str == "double")
    semantics = &llvm::APFloat::IEEEdouble();
  else if (str == "fp80")
    semantics = &llvm::APFloat::x87DoubleExtended();
  else
    return p.emitError(p.getCurrentLocation(), "unknown float type, expected "
                                               "'float', 'double' or 'fp80'");

  APFloat parsedValue(0.0);
  if (p.parseFloat(*semantics, parsedValue))
    return failure();

  value.emplace(parsedValue);
  return success();
}

static ParseResult parseCustomOperationNameEntry(OpAsmParser &p,
                                                 StringAttr &name) {
  FailureOr<InstructionName> opName = p.parseCustomOperationName();
  if (failed(opName))
    return failure();

  name = p.getBuilder().getStringAttr(opName->getStringRef());
  return success();
}

static void printCustomOperationNameEntry(OpAsmPrinter &p, Instruction *,
                                          StringAttr name) {
  p << name.getValue();
}

#include "TestEnums.cpp.inc"
#define GET_TYPEDEF_CLASSES
#include "TestTypes.cpp.inc"
#define GET_ATTRDEF_CLASSES
#include "TestAttributes.cpp.inc"
#define GET_OP_CLASSES
#include "TestOps.cpp.inc"

namespace test {
LogicalResult
WidthType::verify(llvm::function_ref<InFlightDiagnostic()> emitError,
                  unsigned width) {
  if (!width)
    return emitError() << "expected a positive width";
  return success();
}

class TestOpAsmDialectInterface : public OpAsmDialectInterface {
public:
  TestOpAsmDialectInterface() : OpAsmDialectInterface(getDialectNamespace()) {}
  static StringRef getDialectNamespace() { return "test"; }

  std::string
  getResourceKey(const AsmDialectResourceHandle &handle) const override {
    return cast<TestDialectResourceBlobHandle>(handle).getKey().str();
  }
  FailureOr<AsmDialectResourceHandle>
  declareResource(StringRef key) const final {
    return blobManager.insert<TestDialectResourceBlobHandle>(this, key);
  }
  LogicalResult parseResource(AsmParsedResourceEntry &entry) const final {
    FailureOr<AsmResourceBlob> blob = entry.parseAsBlob();
    if (failed(blob))
      return failure();
    blobManager.update(entry.getKey(), std::move(*blob));
    return success();
  }
  void buildResources(
      Block *,
      const llvm::SetVector<AsmDialectResourceHandle> &referencedResources,
      AsmResourceBuilder &provider) const final {
    for (const auto &handle : referencedResources)
      if (auto *blob = cast<TestDialectResourceBlobHandle>(handle).getBlob())
        provider.buildBlob(getResourceKey(handle), *blob);
  }

private:
  mutable DialectResourceBlobManager blobManager;
};

Attribute TestDecimalShapeAttr::parse(AsmParser &parser, Type type) {
  if (parser.parseLess())
    return {};
  SmallVector<int64_t> shape;
  if (failed(parser.parseOptionalGreater())) {
    if (parser.parseDecimalInteger(shape.emplace_back()))
      return {};
    while (failed(parser.parseOptionalGreater()))
      if (parser.parseXInDimensionList() ||
          parser.parseDecimalInteger(shape.emplace_back()))
        return {};
  }
  return get(parser.getContext(), shape);
}

void TestDecimalShapeAttr::print(AsmPrinter &printer) const {
  printer << "<";
  llvm::interleave(getShape(), printer, "x");
  printer << ">";
}

void CustomPropertiesPrinterOp::printProperties(BIRContext *ctx,
                                                OpAsmPrinter &p,
                                                const Properties &properties,
                                                ArrayRef<StringRef> elided) {
  // Reverse the declaration order, leaving separately printed fields out.
  p << " <third = " << properties.third << ", second = " << properties.second;
  if (!llvm::is_contained(elided, "first"))
    p << ", first = " << properties.first;
  p << ">";
}

LogicalResult checkCodeCompletion(Instruction *op, StringRef source);

LogicalResult CompleteOp::verify() {
  return checkCodeCompletion(getInstruction(), getSource());
}

LogicalResult DiagnosticOp::verify() {
  switch (getSeverity()) {
  case Severity::Error:
    return emitError(getMessage());
  case Severity::Warning: {
    auto diag = emitWarning(getMessage());
    if (auto detail = getDetailAttr())
      diag.attachNote() << detail.getValue();
    break;
  }
  case Severity::Remark:
    emitRemark(getMessage());
    break;
  case Severity::Note:
    emitNote(getMessage());
    break;
  }
  return success();
}

ParseResult DeclarationOp::parse(OpAsmParser &parser,
                                 InstructionState &result) {
  auto &attrs = result.attributes;
  StringAttr name, alias;
  if (parser.parseSymbolName(name, "sym_name", attrs))
    return failure();
  (void)parser.parseOptionalSymbolName(alias, "alias", attrs);

  IntegerType type;
  IntegerAttr value;
  if (parser.parseColon() || parser.parseType(type) || parser.parseEqual() ||
      parser.parseAttribute(value, type, "value", attrs))
    return failure();
  if (succeeded(parser.parseOptionalKeyword("with"))) {
    Attribute metadata;
    if (parser.parseAttribute(metadata, "metadata", attrs))
      return failure();
  }
  return parser.parseOptionalAttrDict(attrs);
}

void DeclarationOp::print(OpAsmPrinter &p) {
  p << " ";
  p.printSymbolName(getSymName());
  if (auto alias = getAliasAttr()) {
    p << " ";
    p.printSymbolName(alias.getValue());
  }
  p << " : " << getValue().getType() << " = ";
  p.printAttributeWithoutType(getValue());
  if (Attribute metadata = getInstruction()->getAttr("metadata"))
    p << " with " << metadata;
  p.printOptionalAttrDict(getInstruction()->getAttrs(),
                          {"sym_name", "alias", "value", "metadata"});
}

ParseResult FormatOperandPairOp::parse(OpAsmParser &parser,
                                       InstructionState &result) {
  SmallVector<OpAsmParser::UnresolvedOperand> inputs;
  SmallVector<Type> types;
  SMLoc loc = parser.getCurrentLocation();
  if (parser.parseOperandList(inputs, 2, OpAsmParser::Delimiter::Square) ||
      parser.parseTrailingOperandList(inputs) ||
      parser.parseColonTypeList(types) || parser.parseArrow() ||
      parser.parseTypeListParens(result.types) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  return parser.resolveOperands(inputs, types, loc, result.operands);
}

void FormatOperandPairOp::print(OpAsmPrinter &p) {
  Instruction *op = getInstruction();
  p << " [";
  p.printOperands(op->getOperands().take_front(2), /*printType=*/false);
  p << "]";
  if (!getExtra().empty()) {
    p << ", ";
    p.printOperands(getExtra(), /*printType=*/false);
  }
  p << " : ";
  llvm::interleaveComma(op->getOperandTypes(), p);
  p << " -> (";
  llvm::interleaveComma(op->getResultTypes(), p);
  p << ")";
  p.printOptionalAttrDict(op->getAttrs());
}

ParseResult ParseB64BytesOp::parse(OpAsmParser &parser,
                                   InstructionState &result) {
  std::vector<char> bytes;
  if (parser.parseBase64Bytes(&bytes))
    return failure();
  result.addAttribute("b64", parser.getBuilder().getStringAttr(
                                 StringRef(bytes.data(), bytes.size())));
  return success();
}

void ParseB64BytesOp::print(OpAsmPrinter &p) {
  p << " \"" << llvm::encodeBase64(getB64()) << "\"";
}

ParseResult WrappingRegionOp::parse(OpAsmParser &parser,
                                    InstructionState &result) {
  if (parser.parseOptionalKeyword("wraps"))
    return parser.parseGenericOperationAfterOpName(result);

  // Parse the wrapped op in a region
  Region &body = *result.addRegion();
  body.push_back(new Block);
  Block &block = body.back();
  Instruction *wrappedOp = parser.parseGenericOperation(&block, block.begin());
  if (!wrappedOp)
    return failure();

  return success();
}

LogicalResult WrappingRegionOp::verify() {
  if (!llvm::hasSingleElement(getBody()) || getBody().front().empty())
    return emitOpError("expected a non-empty single block");
  return success();
}

void WrappingRegionOp::print(OpAsmPrinter &p) {
  if (!getInstruction()->getAttrs().empty() ||
      llvm::count_if(getBody().front(),
                     [](Instruction &op) { return op.use_empty(); }) != 1) {
    p.printGenericOp(getInstruction(), /*printOpName=*/false);
    return;
  }
  p << " wraps ";
  Instruction *op = &getBody().front().back();
  p.printGenericOp(op);
  p.printOptionalLocationSpecifier(op->getLoc());
}

void registerTestDialect(bir::DialectRegistry &registry) {
  registry.addInterfaces<TestOpAsmDialectInterface>();
  registry.addTypes<
#define GET_TYPEDEF_LIST
#include "TestTypes.cpp.inc"
      >();
  registry.addAttributes<
#define GET_ATTRDEF_LIST
#include "TestAttributes.cpp.inc"
      >();
  registry.addOperations<
#define GET_OP_LIST
#include "TestOps.cpp.inc"
      >();
}
} // namespace test
