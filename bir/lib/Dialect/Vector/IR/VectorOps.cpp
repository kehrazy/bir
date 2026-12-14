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

#define GET_OP_CLASSES
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"

using namespace bir;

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

void vector::Broadcast::print(OpAsmPrinter &printer) {
  printer << "broadcast(" << getSource() << ')';
}

LogicalResult vector::Step::verify() {
  auto element = dyn_cast<IntegerType>(getType().getElementType());
  if (getType().getShape().size() != 1 || !element || element.getWidth() < 8)
    return emitOpError(
        "expected a rank-one vector of integers at least 8 bits wide");
  return success();
}

void vector::Step::print(OpAsmPrinter &printer) { printer << "step()"; }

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

void vector::Shuffle::print(OpAsmPrinter &printer) {
  printer << "vector.shuffle(" << getInstruction()->getOperands()
          << ") : " << getType();
}

void vector::MaskedLoad::print(OpAsmPrinter &printer) {
  printer << "maskedload(" << getBase() << ", " << getMask() << ", "
          << getPassThru() << ')';
}

void vector::MaskedStore::print(OpAsmPrinter &printer) {
  printer << "maskedstore(" << getBase() << ", " << getMask() << ", "
          << getValueToStore() << ')';
}

void bir::registerVectorDialect(DialectRegistry &registry) {
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"
      >();
}
