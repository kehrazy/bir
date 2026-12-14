//===- BuiltinOps.h - Built-in expressions ----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINOPS_H
#define BIR_IR_BUILTINOPS_H

#define GET_OP_CLASSES
#include "bir/IR/BuiltinOps.h.inc"

namespace bir {
/// Arithmetic reads registers at each occurrence. Existing expression results
/// retain their identity. Integer literals take the other operand's width.
Value operator+(Value lhs, Value rhs);
Value operator+(Value lhs, int64_t rhs);
Value operator+(int64_t lhs, Value rhs);
Value operator-(Value lhs, Value rhs);
Value operator-(Value lhs, int64_t rhs);
Value operator-(int64_t lhs, Value rhs);
Value operator*(Value lhs, Value rhs);
Value operator*(Value lhs, int64_t rhs);
Value operator*(int64_t lhs, Value rhs);
} // namespace bir

#endif // BIR_IR_BUILTINOPS_H
