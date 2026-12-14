//===- BuiltinAttributes.cpp - Built-in attributes ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinAttributes.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::IntegerAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::StringAttr)

namespace bir::detail {
struct IntegerAttrStorage : AttributeStorage {
  using KeyTy = std::pair<Type, APInt>;

  IntegerAttrStorage(Type type, const APInt &value)
      : type(type), value(value) {}
  bool operator==(const KeyTy &key) const {
    return type == key.first && value == key.second;
  }
  static llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second);
  }
  static IntegerAttrStorage *construct(AttributeStorageAllocator &allocator,
                                       const KeyTy &key) {
    return new (allocator.allocate<IntegerAttrStorage>())
        IntegerAttrStorage(key.first, key.second);
  }

  Type type;
  APInt value;
};

struct StringAttrStorage : public AttributeStorage {
  StringAttrStorage(StringRef value, Type type) : type(type), value(value) {}

  using KeyTy = std::pair<StringRef, Type>;
  bool operator==(const KeyTy &key) const {
    return value == key.first && type == key.second;
  }
  static ::llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second);
  }

  static StringAttrStorage *construct(AttributeStorageAllocator &allocator,
                                      const KeyTy &key) {
    return new (allocator.allocate<StringAttrStorage>())
        StringAttrStorage(allocator.copyInto(key.first), key.second);
  }
  Type type;
  StringRef value;
};
} // namespace bir::detail

IntegerAttr IntegerAttr::get(Type type, const APInt &value) {
  assert(value.getBitWidth() == cast<IntegerType>(type).getWidth() &&
         "IntegerAttr::get: APInt bit width must match integer type width");
  return Base::get(type.getContext(), type, value);
}

IntegerAttr IntegerAttr::get(Type type, int64_t value) {
  APInt apValue(cast<IntegerType>(type).getWidth(), value,
                /*isSigned=*/false, /*implicitTrunc=*/true);
  return Base::get(type.getContext(), type, apValue);
}

IntegerType IntegerAttr::getType() const {
  return cast<IntegerType>(getImpl()->type);
}
const APInt &IntegerAttr::getValue() const { return getImpl()->value; }
int64_t IntegerAttr::getInt() const { return getValue().getSExtValue(); }

StringAttr StringAttr::get(BIRContext *context, const Twine &twine) {
  return get(twine, NoneType::get(context));
}

StringAttr StringAttr::get(const Twine &twine, Type type) {
  SmallVector<char, 32> tempStr;
  return Base::get(type.getContext(), twine.toStringRef(tempStr), type);
}

StringRef StringAttr::getValue() const { return getImpl()->value; }
Type StringAttr::getType() const { return getImpl()->type; }
