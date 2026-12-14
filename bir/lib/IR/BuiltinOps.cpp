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

void Deref::print(OpAsmPrinter &printer) {
  printer << '[' << getAddress() << ']';
}

void Load::print(OpAsmPrinter &printer) {
  if (getSource().getOwner() && !isa<RefType>(getSource().getType()))
    printer << "load(" << getSource() << ')';
  else
    printer << getSource();
}

void Store::print(OpAsmPrinter &printer) {
  printer << getDestination() << " = " << getSource();
}

void ZExt::print(OpAsmPrinter &printer) {
  printer << "zext(" << getInput() << ')';
}

ControlFlow Jump::getControlFlow() {
  if (auto constant = getTarget().getOwner<Constant>()) {
    const APInt &address = constant.getValue().getValue();
    if (address.getActiveBits() <= 64)
      return ControlFlow::getJump(address.getZExtValue());
  }
  return ControlFlow::getJump();
}

void Jump::print(OpAsmPrinter &printer) { printer << "jump " << getTarget(); }

ControlFlow Return::getControlFlow() { return ControlFlow::getReturn(); }

void Return::print(OpAsmPrinter &printer) {
  printer << "return";
  if (Value value = getValue())
    printer << ' ' << value;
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
  if (!value.getOwner() || isa<RefType>(value.getType()))
    return builder.load(value);
  return value;
}

Deref OpBuilder::deref(Type elementType, Value address) {
  return Deref::create(*this, RefType::get(elementType),
                       readOperand(*this, address));
}

Store OpBuilder::store(Value destination, Value source) {
  return Store::create(*this, destination, readOperand(*this, source));
}

Add OpBuilder::add(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Add::create(*this, readOperand(*this, lhs), readOperand(*this, rhs),
                     flags);
}

Add OpBuilder::add(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return add(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Add OpBuilder::add(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return add(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Sub OpBuilder::sub(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Sub::create(*this, readOperand(*this, lhs), readOperand(*this, rhs),
                     flags);
}

Sub OpBuilder::sub(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return sub(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Sub OpBuilder::sub(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return sub(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Mul OpBuilder::mul(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Mul::create(*this, readOperand(*this, lhs), readOperand(*this, rhs),
                     flags);
}

Mul OpBuilder::mul(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return mul(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Mul OpBuilder::mul(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return mul(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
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

ZExt OpBuilder::zext(IntegerType type, Value input) {
  return ZExt::create(*this, type, readOperand(*this, input));
}

Jump OpBuilder::jump(uint64_t address) {
  return jump(constant(getIntegerAttr(getI64Type(), APInt(64, address))));
}

Jump OpBuilder::jump(Value target) {
  return Jump::create(*this, readOperand(*this, target));
}

Return OpBuilder::ret(Value value) {
  return Return::create(*this, value ? readOperand(*this, value) : Value{});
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
