//===- VectorOps.cpp - Vector operations ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"

using namespace bir;

static ParseResult parseReductionDims(OpAsmParser &parser,
                                      DenseI64ArrayAttr &dims) {
  SmallVector<int64_t> values;
  if (parser.parseCommaSeparatedList(OpAsmParser::Delimiter::Square, [&] {
        return parser.parseInteger(values.emplace_back());
      }))
    return failure();
  dims = parser.getBuilder().getDenseI64ArrayAttr(values);
  return success();
}

static void printReductionDims(OpAsmPrinter &printer, Instruction *,
                               ArrayRef<int64_t> dims) {
  printer << '[';
  llvm::interleaveComma(dims, printer.getStream());
  printer << ']';
}

#include "bir/Dialect/Vector/IR/VectorEnums.cpp.inc"
#define GET_ATTRDEF_CLASSES
#include "bir/Dialect/Vector/IR/VectorAttributes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"

static LogicalResult
verifyCombiningKind(Instruction *op, vector::CombiningKind kind, Type element) {
  using vector::CombiningKind;
  switch (kind) {
  case CombiningKind::ADD:
  case CombiningKind::MUL:
    return success();
  case CombiningKind::MINUI:
  case CombiningKind::MINSI:
  case CombiningKind::MAXUI:
  case CombiningKind::MAXSI:
  case CombiningKind::AND:
  case CombiningKind::OR:
  case CombiningKind::XOR:
    if (!isa<IntegerType>(element))
      return op->emitOpError("expected integer elements for ") << kind;
    return success();
  case CombiningKind::MINNUMF:
  case CombiningKind::MAXNUMF:
  case CombiningKind::MINIMUMF:
  case CombiningKind::MAXIMUMF:
  case CombiningKind::MINIMUMNUMF:
  case CombiningKind::MAXIMUMNUMF:
    if (!isa<FloatType>(element))
      return op->emitOpError("expected floating-point elements for ") << kind;
    return success();
  }
  llvm_unreachable("unknown combining kind");
}

LogicalResult vector::Reduction::verify() {
  VectorType type = getVector().getType();
  if (type.getShape().size() != 1)
    return emitOpError("expected a rank-one vector");
  if (getType() != type.getElementType())
    return emitOpError("expected result type to match vector element type");

  return verifyCombiningKind(getInstruction(), getKind(),
                             type.getElementType());
}

LogicalResult vector::MultiDimReduction::verify() {
  VectorType source = getSource().getType();
  int64_t rank = source.getShape().size();
  SmallVector<bool> isReduced(rank, false);
  for (int64_t dim : getReductionDims()) {
    if (dim < 0 || dim >= rank)
      return emitOpError("reduction dimension out of range: ") << dim;
    if (isReduced[dim])
      return emitOpError("duplicate reduction dimension: ") << dim;
    isReduced[dim] = true;
  }

  SmallVector<int64_t> targetShape;
  for (auto [i, size] : llvm::enumerate(source.getShape()))
    if (!isReduced[i])
      targetShape.push_back(size);
  Type inferred = source.getElementType();
  if (!targetShape.empty())
    inferred = VectorType::get(targetShape, inferred);
  if (getType() != inferred)
    return emitOpError("destination type ")
           << getType() << " is incompatible with source type " << source;
  return verifyCombiningKind(getInstruction(), getKind(),
                             source.getElementType());
}

LogicalResult vector::Broadcast::verify() {
  Type source = getSource().getType();
  VectorType result = getType();
  if (auto vec = dyn_cast<VectorType>(source)) {
    auto shape = vec.getShape();
    if (shape.size() > result.getShape().size())
      return emitOpError("source rank exceeds result rank");
    for (auto [from, to] :
         llvm::zip_equal(shape, result.getShape().take_back(shape.size())))
      if (from != 1 && from != to)
        return emitOpError("cannot broadcast dimension ")
               << from << " to " << to;
    source = vec.getElementType();
  }
  if (source != result.getElementType())
    return emitOpError("expected matching element types");
  return success();
}

LogicalResult vector::Step::verify() {
  auto element = dyn_cast<IntegerType>(getType().getElementType());
  if (getType().getShape().size() != 1 || !element || element.getWidth() < 8)
    return emitOpError(
        "expected a rank-one vector of integers at least 8 bits wide");
  return success();
}

LogicalResult vector::Shuffle::verify() {
  VectorType lhs = getV1().getType(), rhs = getV2().getType();
  VectorType result = getType();
  for (auto type : {lhs, rhs}) {
    if (type.getElementType() != result.getElementType())
      return emitOpError("expected matching element types");
    if (type.getShape().drop_front() != result.getShape().drop_front())
      return emitOpError("expected matching trailing dimensions");
    if (llvm::is_contained(type.getShape(), -1))
      return emitOpError("expected fixed vector dimensions");
  }
  if (bool(getMaskAttr()) == bool(getIndices()))
    return emitOpError("expected exactly one static mask or vector of indices");
  if (auto indices = getIndices()) {
    VectorType type = indices.getType();
    if (type.getShape().size() != 1 || !isa<IntegerType>(type.getElementType()))
      return emitOpError("expected a rank-one vector of integer indices");
    if (type.getShape().front() <= 0 ||
        type.getShape().front() != result.getShape().front())
      return emitOpError(
          "index count must equal the fixed leading result dimension");
    return success();
  }
  ArrayRef<int64_t> mask = *getMask();
  if (result.getShape().front() != static_cast<int64_t>(mask.size()))
    return emitOpError("mask length must equal the leading result dimension");
  int64_t first = lhs.getShape().front(), second = rhs.getShape().front();
  for (auto [i, index] : llvm::enumerate(mask))
    if (index < -1 || (index >= first && index - first >= second))
      return emitOpError("mask index ")
             << index << " at position " << i << " is out of bounds";
  return success();
}

void bir::registerVectorDialect(DialectRegistry &registry) {
  registry.addAttributes<
#define GET_ATTRDEF_LIST
#include "bir/Dialect/Vector/IR/VectorAttributes.cpp.inc"
      >();
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"
      >();
}
