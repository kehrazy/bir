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

void Sqrt::print(OpAsmPrinter &printer) {
  printer << "sqrt(" << getInput() << ')';
}

void FMA::print(OpAsmPrinter &printer) {
  printer << "fma(" << getLhs() << ", " << getRhs() << ", " << getAddend()
          << ')';
}

void ZExt::print(OpAsmPrinter &printer) {
  printer << "zext(" << getInput() << ')';
}

void SExt::print(OpAsmPrinter &printer) {
  printer << "sext(" << getInput() << ')';
}

void Trunc::print(OpAsmPrinter &printer) {
  printer << "trunc(" << getInput() << ')';
}

void Bitcast::print(OpAsmPrinter &printer) {
  printer << "bitcast(" << getInput() << ')';
}

void Select::print(OpAsmPrinter &printer) {
  printer << "select(" << getCondition() << ", " << getTrueValue() << ", "
          << getFalseValue() << ')';
}

ControlFlow Jump::getControlFlow() {
  if (auto constant = getTarget().getOwner<Constant>()) {
    const APInt &address = cast<IntegerAttr>(constant.getValue()).getValue();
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

Constant OpBuilder::constant(FloatAttr value) {
  return Constant::create(*this, value);
}

Constant OpBuilder::constant(double value) {
  return constant(getF64Type(), value);
}

Constant OpBuilder::constant(FloatType type, double value) {
  return constant(getFloatAttr(type, value));
}

Constant OpBuilder::constant(Type type, int64_t value) {
  return Constant::create(*this, type, value);
}

Load OpBuilder::load(Value source) { return Load::create(*this, source); }

Deref OpBuilder::deref(Type elementType, Value address) {
  return Deref::create(*this, RefType::get(elementType), address);
}

Store OpBuilder::store(Value destination, Value source) {
  return Store::create(*this, destination, source);
}

Add OpBuilder::add(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Add::create(*this, lhs, rhs, flags);
}

Add OpBuilder::add(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return add(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Add OpBuilder::add(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return add(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Sub OpBuilder::sub(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Sub::create(*this, lhs, rhs, flags);
}

Sub OpBuilder::sub(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return sub(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Sub OpBuilder::sub(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return sub(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Mul OpBuilder::mul(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Mul::create(*this, lhs, rhs, flags);
}

Mul OpBuilder::mul(Value lhs, int64_t rhs, FlagWriteAttrInterface flags) {
  return mul(lhs, constant(getElementTypeOrSelf(lhs.getType()), rhs), flags);
}

Mul OpBuilder::mul(int64_t lhs, Value rhs, FlagWriteAttrInterface flags) {
  return mul(constant(getElementTypeOrSelf(rhs.getType()), lhs), rhs, flags);
}

Eq OpBuilder::eq(Value lhs, Value rhs) { return Eq::create(*this, lhs, rhs); }

SLt OpBuilder::slt(Value lhs, Value rhs) {
  return SLt::create(*this, lhs, rhs);
}

ULt OpBuilder::ult(Value lhs, Value rhs) {
  return ULt::create(*this, lhs, rhs);
}

ZExt OpBuilder::zext(Type type, Value input) {
  return ZExt::create(*this, type, input);
}

SExt OpBuilder::sext(Type type, Value input) {
  return SExt::create(*this, type, input);
}

Trunc OpBuilder::trunc(Type type, Value input) {
  return Trunc::create(*this, type, input);
}

Bitcast OpBuilder::bitcast(Type type, Value input) {
  return Bitcast::create(*this, type, input);
}

Select OpBuilder::select(Value condition, Value trueValue, Value falseValue) {
  return Select::create(*this, condition, trueValue, falseValue);
}

And OpBuilder::bitAnd(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return And::create(*this, lhs, rhs, flags);
}

Or OpBuilder::bitOr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Or::create(*this, lhs, rhs, flags);
}

Xor OpBuilder::bitXor(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Xor::create(*this, lhs, rhs, flags);
}

Shl OpBuilder::shl(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Shl::create(*this, lhs, rhs, flags);
}

LShr OpBuilder::lshr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return LShr::create(*this, lhs, rhs, flags);
}

AShr OpBuilder::ashr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return AShr::create(*this, lhs, rhs, flags);
}

Add OpBuilder::add(Value lhs, Value rhs, Value roundingMode) {
  return Add::create(*this, lhs, rhs, {}, roundingMode);
}

Sub OpBuilder::sub(Value lhs, Value rhs, Value roundingMode) {
  return Sub::create(*this, lhs, rhs, {}, roundingMode);
}

Mul OpBuilder::mul(Value lhs, Value rhs, Value roundingMode) {
  return Mul::create(*this, lhs, rhs, {}, roundingMode);
}

Div OpBuilder::div(Value lhs, Value rhs, Value roundingMode) {
  return Div::create(*this, lhs, rhs, {}, roundingMode);
}

Sqrt OpBuilder::sqrt(Value input, Value roundingMode) {
  return Sqrt::create(*this, input, roundingMode);
}

FMA OpBuilder::fma(Value lhs, Value rhs, Value addend, Value roundingMode) {
  return FMA::create(*this, lhs, rhs, addend, roundingMode);
}

Jump OpBuilder::jump(uint64_t address) {
  return jump(constant(getIntegerAttr(getI64Type(), APInt(64, address))));
}

Jump OpBuilder::jump(Value target) { return Jump::create(*this, target); }

Return OpBuilder::ret(Value value) { return Return::create(*this, value); }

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
