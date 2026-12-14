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
template <typename T>
std::enable_if_t<std::is_floating_point_v<T>, Constant>
OpBuilder::constant(T value) {
  return constant(std::is_same_v<T, float> ? getF32Type() : getF64Type(),
                  value);
}

template <typename T>
std::enable_if_t<std::is_floating_point_v<T>, Constant>
OpBuilder::constant(Type type, T value) {
  auto element = dyn_cast<FloatType>(getLiteralType(type));
  if (!element)
    element = getF64Type();
  return Constant::create(*this, type, getFloatAttr(element, value));
}

/// Numeric literals take the shape and element width of the other operand.
template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Add>
OpBuilder::add(Value lhs, T rhs, FlagWriteAttrInterface flags) {
  return add(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Add>
OpBuilder::add(T lhs, Value rhs, FlagWriteAttrInterface flags) {
  return add(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Value operator+(Value lhs, Value rhs);

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator+(Value lhs, T rhs) {
  return OpBuilder(lhs.getContext()).add(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator+(T lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).add(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Sub>
OpBuilder::sub(Value lhs, T rhs, FlagWriteAttrInterface flags) {
  return sub(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Sub>
OpBuilder::sub(T lhs, Value rhs, FlagWriteAttrInterface flags) {
  return sub(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Value operator-(Value lhs, Value rhs);

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator-(Value lhs, T rhs) {
  return OpBuilder(lhs.getContext()).sub(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator-(T lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).sub(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Mul>
OpBuilder::mul(Value lhs, T rhs, FlagWriteAttrInterface flags) {
  return mul(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Mul>
OpBuilder::mul(T lhs, Value rhs, FlagWriteAttrInterface flags) {
  return mul(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Value operator*(Value lhs, Value rhs);

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator*(Value lhs, T rhs) {
  return OpBuilder(lhs.getContext()).mul(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator*(T lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).mul(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Div> OpBuilder::div(Value lhs,
                                                              T rhs) {
  return div(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs));
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Div> OpBuilder::div(T lhs,
                                                              Value rhs) {
  return div(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs);
}

Value operator/(Value lhs, Value rhs);

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator/(Value lhs, T rhs) {
  return OpBuilder(lhs.getContext()).div(lhs, rhs);
}

template <typename T>
std::enable_if_t<std::is_arithmetic_v<T>, Value> operator/(T lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).div(lhs, rhs);
}

// Single-result operations also convert to Instruction *. Prefer arithmetic
// on the result when built-in pointer arithmetic would be viable.
template <typename OpTy, typename T>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>() &&
                     std::is_arithmetic_v<T>,
                 Value>
operator+(OpTy lhs, T rhs) {
  return lhs.getResult() + rhs;
}

template <typename OpTy, typename T>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>() &&
                     std::is_arithmetic_v<T>,
                 Value>
operator+(T lhs, OpTy rhs) {
  return lhs + rhs.getResult();
}

template <typename OpTy, typename T>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>() &&
                     std::is_arithmetic_v<T>,
                 Value>
operator-(OpTy lhs, T rhs) {
  return lhs.getResult() - rhs;
}

template <typename OpTy>
std::enable_if_t<OpTy::template hasTrait<OpTrait::OneResult>(), Value>
operator-(OpTy lhs, Value rhs) {
  return lhs.getResult() - rhs;
}
} // namespace bir

#endif // BIR_IR_BUILTINOPS_H
