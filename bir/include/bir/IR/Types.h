//===- Types.h - Expression result types ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_TYPES_H
#define BIR_IR_TYPES_H

#include "bir/IR/BIRContext.h"
#include "mlir/Support/StorageUniquer.h"

namespace bir {
using TypeStorageAllocator = mlir::StorageUniquer::StorageAllocator;
class TypeStorage : public mlir::StorageUniquer::BaseStorage {
public:
  TypeID getTypeID() const { return typeID; }
  BIRContext *getContext() const { return context; }

private:
  BIRContext *context;
  TypeID typeID;
  friend class Type;
};

/// An immutable type uniqued within a BIRContext.
class Type {
public:
  Type() = default;
  Type(std::nullptr_t) {}
  explicit Type(TypeStorage *impl) : impl(impl) {}

  explicit operator bool() const { return impl != nullptr; }
  bool operator==(Type other) const { return impl == other.impl; }
  bool operator!=(Type other) const { return !(*this == other); }

  TypeID getTypeID() const { return impl->getTypeID(); }
  BIRContext *getContext() const { return impl->getContext(); }
  TypeStorage *getImpl() const { return impl; }

  template <typename ConcreteType, typename StorageType>
  class TypeBase;

private:
  TypeStorage *impl = nullptr;
};

template <typename ConcreteType, typename StorageType>
class Type::TypeBase : public Type {
public:
  using Base = TypeBase;
  using Type::Type;

  static bool classof(Type type) {
    return type.getTypeID() == TypeID::get<ConcreteType>();
  }

protected:
  StorageType *getImpl() const {
    return static_cast<StorageType *>(Type::getImpl());
  }

  template <typename... Args>
  static ConcreteType get(BIRContext *context, Args &&...args) {
    auto &uniquer = context->getTypeUniquer();
    TypeID id = TypeID::get<ConcreteType>();
    if (!uniquer.isParametricStorageInitialized(id))
      uniquer.registerParametricStorageType<StorageType>(id);
    auto initialize = [=](StorageType *storage) {
      storage->typeID = id;
      storage->context = context;
    };
    return ConcreteType(
        uniquer.get<StorageType>(initialize, id, std::forward<Args>(args)...));
  }
};

namespace detail {
struct IntegerTypeStorage;
} // namespace detail

/// A fixed-width bit string. Signedness is a property of the operation.
class IntegerType
    : public Type::TypeBase<IntegerType, detail::IntegerTypeStorage> {
public:
  using Base::Base;
  static IntegerType get(BIRContext *context, unsigned width);
  unsigned getWidth() const;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::IntegerType)

namespace llvm {
template <>
struct PointerLikeTypeTraits<bir::Type> {
  static void *getAsVoidPointer(bir::Type type) { return type.getImpl(); }
  static bir::Type getFromVoidPointer(void *ptr) {
    return bir::Type(static_cast<bir::TypeStorage *>(ptr));
  }
  static constexpr int NumLowBitsAvailable = 3;
};

template <typename To, typename From>
struct CastInfo<To, From, std::enable_if_t<std::is_base_of_v<bir::Type, From>>>
    : NullableValueCastFailed<To>,
      DefaultDoCastIfPossible<To, From, CastInfo<To, From>> {
  static bool isPossible(bir::Type type) {
    if constexpr (std::is_base_of_v<To, From>)
      return true;
    else
      return To::classof(type);
  }
  static To doCast(bir::Type type) { return To(type.getImpl()); }
};
} // namespace llvm

#endif // BIR_IR_TYPES_H
