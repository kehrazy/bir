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

void Unknown::print(OpAsmPrinter &printer) { printer << '?'; }

void Constant::print(OpAsmPrinter &printer) {
  printer.printAttributeWithoutType(getValue());
}

void Load::getEffects(
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) {
  effects.emplace_back(MemoryEffects::Read::get(), &getSourceMutable());
}

void Store::getEffects(
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) {
  effects.emplace_back(MemoryEffects::Write::get(), &getDestinationMutable());
}

void Load::print(OpAsmPrinter &printer) {
  if (getSource().getOwner())
    printer << "load(" << getSource() << ')';
  else
    printer << getSource();
}

void Store::print(OpAsmPrinter &printer) {
  printer << getDestination() << " = " << getSource();
}

Unknown OpBuilder::unknown(Type type) { return Unknown::create(*this, type); }

Constant OpBuilder::constant(IntegerAttr value) {
  return Constant::create(*this, value);
}

Constant OpBuilder::constant(Type type, int64_t value) {
  return Constant::create(*this, type, value);
}

Load OpBuilder::load(Value source) { return Load::create(*this, source); }

static Value readOperand(OpBuilder &builder, Value value) {
  if (!value.getOwner())
    return builder.load(value);
  return value;
}

Store OpBuilder::store(Value destination, Value source) {
  return Store::create(*this, destination, readOperand(*this, source));
}

Add OpBuilder::add(Value lhs, Value rhs) {
  return Add::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

Add OpBuilder::add(Value lhs, int64_t rhs) {
  return add(lhs, constant(lhs.getType(), rhs));
}

Add OpBuilder::add(int64_t lhs, Value rhs) {
  return add(constant(rhs.getType(), lhs), rhs);
}

Sub OpBuilder::sub(Value lhs, Value rhs) {
  return Sub::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

Sub OpBuilder::sub(Value lhs, int64_t rhs) {
  return sub(lhs, constant(lhs.getType(), rhs));
}

Sub OpBuilder::sub(int64_t lhs, Value rhs) {
  return sub(constant(rhs.getType(), lhs), rhs);
}

Mul OpBuilder::mul(Value lhs, Value rhs) {
  return Mul::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

Mul OpBuilder::mul(Value lhs, int64_t rhs) {
  return mul(lhs, constant(lhs.getType(), rhs));
}

Mul OpBuilder::mul(int64_t lhs, Value rhs) {
  return mul(constant(rhs.getType(), lhs), rhs);
}

Eq OpBuilder::eq(Value lhs, Value rhs) {
  return Eq::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

SLt OpBuilder::slt(Value lhs, Value rhs) {
  return SLt::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

ULt OpBuilder::ult(Value lhs, Value rhs) {
  return ULt::create(*this, readOperand(*this, lhs), readOperand(*this, rhs));
}

Value bir::operator+(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).add(lhs, rhs);
}

Value bir::operator+(Value lhs, int64_t rhs) {
  return OpBuilder(lhs.getContext()).add(lhs, rhs);
}

Value bir::operator+(int64_t lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).add(lhs, rhs);
}

Value bir::operator-(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).sub(lhs, rhs);
}

Value bir::operator-(Value lhs, int64_t rhs) {
  return OpBuilder(lhs.getContext()).sub(lhs, rhs);
}

Value bir::operator-(int64_t lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).sub(lhs, rhs);
}

Value bir::operator*(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).mul(lhs, rhs);
}

Value bir::operator*(Value lhs, int64_t rhs) {
  return OpBuilder(lhs.getContext()).mul(lhs, rhs);
}

Value bir::operator*(int64_t lhs, Value rhs) {
  return OpBuilder(rhs.getContext()).mul(lhs, rhs);
}
