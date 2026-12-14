//===- Attributes.h - Attribute storage and utilities -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_ATTRIBUTES_H
#define BIR_IR_ATTRIBUTES_H

#include "bir/IR/StorageUniquerSupport.h"
#include "llvm/ADT/Hashing.h"

namespace bir {
namespace detail {
struct AttributeUniquer;
} // namespace detail

using AttributeStorageAllocator = mlir::StorageUniquer::StorageAllocator;
class AttributeStorage : public mlir::StorageUniquer::BaseStorage {
public:
  TypeID getTypeID() const { return typeID; }
  BIRContext *getContext() const { return context; }

private:
  BIRContext *context;
  TypeID typeID;
  friend struct detail::AttributeUniquer;
};

/// An immutable attribute uniqued within a BIRContext.
class Attribute {
public:
  /// Utility class for implementing attributes.
  template <typename ConcreteAttr, typename BaseType, typename StorageType,
            template <typename T> class... Traits>
  using AttrBase = detail::StorageUserBase<ConcreteAttr, BaseType, StorageType,
                                           detail::AttributeUniquer, Traits...>;

  using ImplType = AttributeStorage;
  using ValueType = void;

  constexpr Attribute() = default;
  /* implicit */ Attribute(const ImplType *impl)
      : impl(const_cast<ImplType *>(impl)) {}

  Attribute(const Attribute &other) = default;
  Attribute &operator=(const Attribute &other) = default;

  bool operator==(Attribute other) const { return impl == other.impl; }
  bool operator!=(Attribute other) const { return !(*this == other); }
  explicit operator bool() const { return impl; }

  bool operator!() const { return impl == nullptr; }
  TypeID getTypeID() const { return impl->getTypeID(); }
  BIRContext *getContext() const { return impl->getContext(); }
  ImplType *getImpl() const { return impl; }

  void print(raw_ostream &os, bool elideType = false) const;
  LLVM_DUMP_METHOD void dump() const;

  /// Methods for supporting PointerLikeTypeTraits.
  const void *getAsOpaquePointer() const {
    return static_cast<const void *>(impl);
  }
  static Attribute getFromOpaquePointer(const void *pointer) {
    return Attribute(reinterpret_cast<ImplType *>(const_cast<void *>(pointer)));
  }

protected:
  ImplType *impl = nullptr;
};

inline raw_ostream &operator<<(raw_ostream &os, Attribute attr) {
  attr.print(os);
  return os;
}

inline llvm::hash_code hash_value(Attribute arg) {
  return llvm::hash_value(arg.getImpl());
}

namespace detail {
struct AttributeUniquer {
  template <typename T, typename... Args>
  static T get(BIRContext *ctx, Args &&...args) {
    using Storage = typename T::ImplType;
    auto &uniquer = ctx->getAttributeUniquer();
    TypeID id = T::getTypeID();
    auto initialize = [=](Storage *storage) {
      storage->typeID = id;
      storage->context = ctx;
    };
    if constexpr (std::is_same_v<Storage, AttributeStorage>) {
      static_assert(sizeof...(Args) == 0,
                    "singleton attributes have no parameters");
      if (!uniquer.isSingletonStorageInitialized(id))
        uniquer.registerSingletonStorageType<Storage>(id, initialize);
      return T(uniquer.get<Storage>(id));
    } else {
      if (!uniquer.isParametricStorageInitialized(id))
        uniquer.registerParametricStorageType<Storage>(id);
      return T(
          uniquer.get<Storage>(initialize, id, std::forward<Args>(args)...));
    }
  }
};
} // namespace detail
} // namespace bir

namespace llvm {
template <>
struct DenseMapInfo<bir::Attribute> {
  static unsigned getHashValue(bir::Attribute val) {
    return bir::hash_value(val);
  }
  static bool isEqual(bir::Attribute lhs, bir::Attribute rhs) {
    return lhs == rhs;
  }
};

template <>
struct PointerLikeTypeTraits<bir::Attribute> {
  static void *getAsVoidPointer(bir::Attribute attr) { return attr.getImpl(); }
  static bir::Attribute getFromVoidPointer(void *ptr) {
    return bir::Attribute(static_cast<bir::AttributeStorage *>(ptr));
  }
  static constexpr int NumLowBitsAvailable = 3;
};

template <typename To, typename From>
struct CastInfo<To, From,
                std::enable_if_t<std::is_base_of_v<bir::Attribute, From>>>
    : NullableValueCastFailed<To>,
      DefaultDoCastIfPossible<To, From, CastInfo<To, From>> {
  static bool isPossible(bir::Attribute attr) {
    if constexpr (std::is_base_of_v<To, From>)
      return true;
    else
      return To::classof(attr);
  }
  static To doCast(bir::Attribute attr) { return To(attr.getImpl()); }
};
} // namespace llvm

#endif // BIR_IR_ATTRIBUTES_H
