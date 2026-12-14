//===- BuiltinTypes.cpp - Built-in expression types -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinTypes.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::IntegerType)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::NoneType)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::PlaceType)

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

struct PlaceTypeStorage : TypeStorage {
  using KeyTy = Type;
  explicit PlaceTypeStorage(Type elementType) : elementType(elementType) {}
  bool operator==(KeyTy key) const { return elementType == key; }
  static PlaceTypeStorage *construct(TypeStorageAllocator &allocator,
                                     KeyTy key) {
    return new (allocator.allocate<PlaceTypeStorage>()) PlaceTypeStorage(key);
  }

  Type elementType;
};
} // namespace bir::detail

IntegerType IntegerType::get(BIRContext *context, unsigned width) {
  assert(width && "expected a nonzero bit width");
  return Base::get(context, width);
}

unsigned IntegerType::getWidth() const { return getImpl()->width; }

PlaceType PlaceType::get(Type elementType) {
  return Base::get(elementType.getContext(), elementType);
}

Type PlaceType::getElementType() const { return getImpl()->elementType; }
