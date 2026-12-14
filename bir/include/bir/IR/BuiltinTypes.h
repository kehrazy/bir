//===- BuiltinTypes.h - Built-in expression types ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINTYPES_H
#define BIR_IR_BUILTINTYPES_H

#include "bir/IR/Types.h"

#define GET_TYPEDEF_CLASSES
#include "bir/IR/BuiltinTypes.h.inc"

namespace bir {
/// Return the element type of a reference, or the type itself for a plain
/// value.
inline Type getElementTypeOrSelf(Type type) {
  if (auto ref = dyn_cast<RefType>(type))
    return ref.getElementType();
  return type;
}

/// A uniform literal retains its full payload until the target determines
/// the element width.
Type getLiteralType(Type type);

/// Return the mask with one bit per element of the given type.
Type getMaskType(Type type);

bool isBitsLike(Type type);
bool isFloatLike(Type type);

/// Return true for a binary16, binary32 or binary64 bit pattern per element.
bool isIEEEBinary(Type type);

/// Return true if the shape is preserved and each element grows wider.
bool isIntegerExtension(Type input, Type result);

/// Require the same statically known number of bits.
bool haveSameBitWidth(Type lhs, Type rhs);

namespace detail {
struct IntegerTypeStorage;
} // namespace detail

/// A fixed-width bit string. Signedness is a property of the operation.
class IntegerType
    : public Type::TypeBase<IntegerType, Type, detail::IntegerTypeStorage> {
public:
  using Base::Base;
  static IntegerType get(BIRContext *context, unsigned width);
  unsigned getWidth() const;
};

class NoneType : public Type::TypeBase<NoneType, Type, TypeStorage> {
public:
  using Base::Base;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::IntegerType)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::NoneType)

#endif // BIR_IR_BUILTINTYPES_H
