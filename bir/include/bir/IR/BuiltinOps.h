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
/// Arithmetic preserves its operands. Integer literals take the other
/// operand's width.
Value operator+(Value lhs, Value rhs);
Value operator+(Value lhs, int64_t rhs);
Value operator+(int64_t lhs, Value rhs);
Value operator-(Value lhs, Value rhs);
Value operator-(Value lhs, int64_t rhs);
Value operator-(int64_t lhs, Value rhs);
Value operator*(Value lhs, Value rhs);
Value operator*(Value lhs, int64_t rhs);
Value operator*(int64_t lhs, Value rhs);

// Single-result operations also convert to Instruction *. Prefer arithmetic
// on the result when built-in pointer arithmetic would be viable.
template <typename OpTy>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>(), Value>
operator+(OpTy lhs, int64_t rhs) {
  return lhs.getResult() + rhs;
}

template <typename OpTy>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>(), Value>
operator+(int64_t lhs, OpTy rhs) {
  return lhs + rhs.getResult();
}

template <typename OpTy>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>(), Value>
operator-(OpTy lhs, int64_t rhs) {
  return lhs.getResult() - rhs;
}

template <typename OpTy>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>(), Value>
operator-(OpTy lhs, Value rhs) {
  return lhs.getResult() - rhs;
}
} // namespace bir

#endif // BIR_IR_BUILTINOPS_H
