//===- BuiltinTypes.cpp - Built-in expression types -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/OpImplementation.h"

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

void RefType::print(AsmPrinter &printer) const {
  printer << getMnemonic() << '<' << getElementType() << '>';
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
