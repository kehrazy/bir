//===- VectorOps.cpp - Vector operations ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/Vector/IR/VectorOps.h"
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

void vector::MaskedLoad::print(OpAsmPrinter &printer) {
  printer << "maskedload(" << getBase() << ", " << getMask() << ", "
          << getPassThru() << ')';
}

void vector::MaskedStore::print(OpAsmPrinter &printer) {
  printer << "maskedstore(" << getBase() << ", " << getMask() << ", "
          << getValueToStore() << ')';
}
