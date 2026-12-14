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

void vector::MaskedLoad::print(OpAsmPrinter &printer) {
  printer << "maskedload(" << getBase() << ", " << getMask() << ", "
          << getPassThru() << ')';
}

void vector::MaskedStore::print(OpAsmPrinter &printer) {
  printer << "maskedstore(" << getBase() << ", " << getMask() << ", "
          << getValueToStore() << ')';
}
