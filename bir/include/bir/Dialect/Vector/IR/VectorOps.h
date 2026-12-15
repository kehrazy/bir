//===- VectorOps.h - Vector operations --------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_DIALECT_VECTOR_IR_VECTOROPS_H
#define BIR_DIALECT_VECTOR_IR_VECTOROPS_H

#include "bir/Dialect/Vector/IR/VectorEnums.h.inc"
#define GET_ATTRDEF_CLASSES
#include "bir/Dialect/Vector/IR/VectorAttributes.h.inc"

#define GET_OP_CLASSES
#include "bir/Dialect/Vector/IR/VectorOps.h.inc"

namespace bir {
class DialectRegistry;
void registerVectorDialect(DialectRegistry &registry);
} // namespace bir

#endif // BIR_DIALECT_VECTOR_IR_VECTOROPS_H
