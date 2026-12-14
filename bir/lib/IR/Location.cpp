//===- Location.cpp - Location attributes ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Location.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::UnknownLoc)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::ByteRangeLoc)

namespace bir::detail {
struct ByteRangeLocStorage : AttributeStorage {
  using KeyTy = std::tuple<uint64_t, uint64_t, Attribute>;

  explicit ByteRangeLocStorage(const KeyTy &key) : key(key) {}
  bool operator==(const KeyTy &other) const { return key == other; }
  static llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_value(key);
  }

  static ByteRangeLocStorage *construct(AttributeStorageAllocator &allocator,
                                        const KeyTy &key) {
    return new (allocator.allocate<ByteRangeLocStorage>())
        ByteRangeLocStorage(key);
  }

  KeyTy key;
};
} // namespace bir::detail

ByteRangeLoc ByteRangeLoc::get(BIRContext *context, uint64_t offset,
                               uint64_t length, Attribute view) {
  assert((!view || view.getContext() == context) &&
         "view belongs to another context");
  return Base::get(context, offset, length, view);
}
uint64_t ByteRangeLoc::getOffset() const { return std::get<0>(getImpl()->key); }
uint64_t ByteRangeLoc::getLength() const { return std::get<1>(getImpl()->key); }
Attribute ByteRangeLoc::getView() const { return std::get<2>(getImpl()->key); }
