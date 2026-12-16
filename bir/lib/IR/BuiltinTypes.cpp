//===- BuiltinTypes.cpp - Built-in expression types -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/Support/MathExtras.h"

#define GET_TYPEDEF_CLASSES
#include "bir/IR/BuiltinTypes.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::IntegerType)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::NoneType)

namespace bir::detail {
struct IntegerTypeStorage : TypeStorage {
  using KeyTy = unsigned;

  explicit IntegerTypeStorage(unsigned width) : width(width) {}

  bool operator==(KeyTy key) const { return width == key; }

  static IntegerTypeStorage *construct(TypeStorageAllocator &allocator,
                                       KeyTy key) {
    return new (allocator.allocate<IntegerTypeStorage>())
        IntegerTypeStorage(key);
  }

  unsigned width;
};
} // namespace bir::detail

IntegerType IntegerType::get(BIRContext *context, unsigned width) {
  assert(width && "expected a nonzero bit width");
  return Base::get(context, width);
}

unsigned IntegerType::getWidth() const { return getImpl()->width; }

void FunctionType::print(AsmPrinter &printer) const {
  printer.printFunctionalType(getInputs(), getResults());
}

void RefType::print(AsmPrinter &printer) const {
  printer << getMnemonic() << '<' << getElementType() << '>';
}

FloatType FloatType::getF4E2M1FN(BIRContext *context) {
  return Base::get(context, APFloat::S_Float4E2M1FN);
}

FloatType FloatType::getF6E2M3FN(BIRContext *context) {
  return Base::get(context, APFloat::S_Float6E2M3FN);
}

FloatType FloatType::getF6E3M2FN(BIRContext *context) {
  return Base::get(context, APFloat::S_Float6E3M2FN);
}

FloatType FloatType::getF8E4M3FN(BIRContext *context) {
  return Base::get(context, APFloat::S_Float8E4M3FN);
}

FloatType FloatType::getF8E5M2(BIRContext *context) {
  return Base::get(context, APFloat::S_Float8E5M2);
}

FloatType FloatType::getF8E5M3FNU(BIRContext *context) {
  return Base::get(context, APFloat::S_Float8E5M3FNU);
}

FloatType FloatType::getBF16(BIRContext *context) {
  return Base::get(context, APFloat::S_BFloat);
}

unsigned FloatType::getWidth() const {
  return APFloat::semanticsSizeInBits(getFloatSemantics());
}

const llvm::fltSemantics &FloatType::getFloatSemantics() const {
  return APFloat::EnumToSemantics(getFormat());
}

void FloatType::print(AsmPrinter &printer) const {
  switch (getFormat()) {
  case APFloat::S_Float4E2M1FN:
    printer << "f4E2M1FN";
    return;
  case APFloat::S_Float6E2M3FN:
    printer << "f6E2M3FN";
    return;
  case APFloat::S_Float6E3M2FN:
    printer << "f6E3M2FN";
    return;
  case APFloat::S_Float8E4M3FN:
    printer << "f8E4M3FN";
    return;
  case APFloat::S_Float8E5M2:
    printer << "f8E5M2";
    return;
  case APFloat::S_Float8E5M3FNU:
    printer << "f8E5M3FNU";
    return;
  case APFloat::S_BFloat:
    printer << "bf16";
    return;
  default:
    printer << getMnemonic() << getWidth();
    return;
  }
}

void DynamicFloatType::print(AsmPrinter &printer) const {
  printer << getMnemonic();
}

void VectorType::print(AsmPrinter &printer) const {
  printer << getMnemonic() << '<';
  for (int64_t dim : getShape()) {
    if (dim == -1)
      printer << '?';
    else
      printer << dim;
    printer << 'x';
  }
  if (isa<NoneType>(getElementType()))
    printer << '?';
  else
    printer << getElementType();
  printer << '>';
}

Type bir::getLiteralType(Type type) {
  if (auto vector = dyn_cast<VectorType>(type)) {
    if (isa<NoneType>(vector.getElementType()))
      return IntegerType::get(type.getContext(), 64);
    return vector.getElementType();
  }
  return type;
}

Type bir::getMaskType(Type type) {
  auto bit = IntegerType::get(type.getContext(), 1);
  if (auto vec = dyn_cast<VectorType>(type))
    return VectorType::get(vec.getShape(), bit);
  return bit;
}

bool bir::isBitsLike(Type type) {
  if (auto vec = dyn_cast<VectorType>(type))
    return isa<IntegerType, NoneType>(vec.getElementType());
  return isa<IntegerType>(type);
}

bool bir::isFloatLike(Type type) {
  if (auto vec = dyn_cast<VectorType>(type))
    return isa<FloatType, DynamicFloatType>(vec.getElementType());
  return isa<FloatType>(type);
}

unsigned bir::getFloatWidth(Type type) {
  return cast<FloatType>(getLiteralType(type)).getWidth();
}

Type bir::getIntSameWidth(Type type) {
  if (auto vec = dyn_cast<VectorType>(type))
    if (isa<DynamicFloatType>(vec.getElementType()))
      return VectorType::get(vec.getShape(), NoneType::get(type.getContext()));
  auto bits = IntegerType::get(type.getContext(), getFloatWidth(type));
  if (auto vec = dyn_cast<VectorType>(type))
    return VectorType::get(vec.getShape(), bits);
  return bits;
}

bool bir::isFloatExtension(Type input, Type result) {
  auto from = dyn_cast<FloatType>(getLiteralType(input));
  auto to = dyn_cast<FloatType>(getLiteralType(result));
  return from && to && from.getWidth() < to.getWidth();
}

bool bir::isIntegerExtension(Type input, Type result) {
  if (auto from = dyn_cast<VectorType>(input)) {
    auto to = dyn_cast<VectorType>(result);
    if (!to || from.getShape() != to.getShape())
      return false;
    input = from.getElementType();
    result = to.getElementType();
  }
  auto narrow = dyn_cast<IntegerType>(input);
  auto wide = dyn_cast<IntegerType>(result);
  return narrow && wide && narrow.getWidth() < wide.getWidth();
}

std::optional<int64_t> bir::getBitWidth(Type type) {
  if (auto bits = dyn_cast<IntegerType>(type))
    return bits.getWidth();
  if (auto fp = dyn_cast<FloatType>(type))
    return fp.getWidth();
  auto vec = dyn_cast<VectorType>(type);
  if (!vec)
    return std::nullopt;
  auto element = getBitWidth(vec.getElementType());
  if (!element)
    return std::nullopt;
  int64_t width = *element;
  for (int64_t size : vec.getShape())
    if (size < 0 || llvm::MulOverflow(width, size, width))
      return std::nullopt;
  return width;
}

bool bir::haveSameBitWidth(Type lhs, Type rhs) {
  auto width = getBitWidth(lhs);
  return width && width == getBitWidth(rhs);
}
