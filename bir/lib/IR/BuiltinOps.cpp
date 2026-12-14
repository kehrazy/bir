//===- BuiltinOps.cpp - Built-in expressions ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"

#define GET_OP_CLASSES
#include "bir/IR/BuiltinOps.cpp.inc"

using namespace bir;

Load OpBuilder::load(Value source) { return Load::create(*this, source); }

static Value readOperand(OpBuilder &builder, Value value) {
  if (isa<Register>(value))
    return builder.load(value);
  return value;
}

Store OpBuilder::store(Value destination, Value source) {
  return Store::create(*this, destination, readOperand(*this, source));
}

template <typename BinaryOp>
static Value buildBinaryOp(Value lhs, Value rhs) {
  OpBuilder builder(lhs.getContext());
  return BinaryOp::create(builder, readOperand(builder, lhs),
                          readOperand(builder, rhs));
}

static Value buildConstant(Type type, int64_t value) {
  OpBuilder builder(type.getContext());
  return Constant::create(builder, type, value);
}

Value bir::operator+(Value lhs, Value rhs) {
  return buildBinaryOp<Add>(lhs, rhs);
}

Value bir::operator+(Value lhs, int64_t rhs) {
  return lhs + buildConstant(lhs.getType(), rhs);
}

Value bir::operator+(int64_t lhs, Value rhs) {
  return buildConstant(rhs.getType(), lhs) + rhs;
}

Value bir::operator-(Value lhs, Value rhs) {
  return buildBinaryOp<Sub>(lhs, rhs);
}

Value bir::operator-(Value lhs, int64_t rhs) {
  return lhs - buildConstant(lhs.getType(), rhs);
}

Value bir::operator-(int64_t lhs, Value rhs) {
  return buildConstant(rhs.getType(), lhs) - rhs;
}

Value bir::operator*(Value lhs, Value rhs) {
  return buildBinaryOp<Mul>(lhs, rhs);
}

Value bir::operator*(Value lhs, int64_t rhs) {
  return lhs * buildConstant(lhs.getType(), rhs);
}

Value bir::operator*(int64_t lhs, Value rhs) {
  return buildConstant(rhs.getType(), lhs) * rhs;
}
