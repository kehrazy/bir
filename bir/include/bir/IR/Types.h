//===- Types.h - Expression result types ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_TYPES_H
#define BIR_IR_TYPES_H

#include "bir/IR/StorageUniquerSupport.h"
#include "llvm/ADT/Hashing.h"

namespace bir {
class Type;
namespace detail {
struct TypeUniquer;
} // namespace detail

/// Information shared by all instances of a type class in one context.
class AbstractType {
public:
  using HasTraitFn = bool (*)(TypeID);
  using PrintAssemblyFn = void (*)(Type, AsmPrinter &);

  template <typename T>
  static AbstractType get(BIRContext *context) {
    return AbstractType(context, T::getTypeID(), T::getHasTraitFn(),
                        T::getInterfaceMap(),
                        detail::getPrintAssemblyFn<T, Type>());
  }

  AbstractType(BIRContext *context, TypeID typeID, HasTraitFn hasTrait,
               mlir::detail::InterfaceMap &&interfaceMap,
               PrintAssemblyFn printAssembly)
      : context(context), typeID(typeID), hasTraitFn(hasTrait),
        interfaceMap(std::move(interfaceMap)), printAssembly(printAssembly) {}

  PrintAssemblyFn getPrintAssemblyFn() const { return printAssembly; }

  template <typename T>
  typename T::Concept *getInterface() const {
    return interfaceMap.lookup<T>();
  }

  TypeID getTypeID() const { return typeID; }
  BIRContext *getContext() const { return context; }

  template <template <typename T> class Trait>
  bool hasTrait() const {
    return hasTraitFn(TypeID::get<Trait>());
  }

private:
  BIRContext *context;
  TypeID typeID;
  HasTraitFn hasTraitFn;
  mlir::detail::InterfaceMap interfaceMap;
  PrintAssemblyFn printAssembly;
};

using TypeStorageAllocator = mlir::StorageUniquer::StorageAllocator;
class TypeStorage : public mlir::StorageUniquer::BaseStorage {
public:
  const AbstractType &getAbstractType() const { return *abstractType; }

private:
  const AbstractType *abstractType;
  friend struct detail::TypeUniquer;
};

/// An immutable type uniqued within a BIRContext.
class Type {
public:
  /// Utility class for implementing types.
  template <typename ConcreteType, typename BaseType, typename StorageType,
            template <typename T> class... Traits>
  using TypeBase = detail::StorageUserBase<ConcreteType, BaseType, StorageType,
                                           detail::TypeUniquer, Traits...>;

  using ImplType = TypeStorage;
  constexpr Type() = default;
  /* implicit */ Type(const ImplType *impl)
      : impl(const_cast<ImplType *>(impl)) {}

  Type(const Type &other) = default;
  Type &operator=(const Type &other) = default;

  bool operator==(Type other) const { return impl == other.impl; }
  bool operator!=(Type other) const { return !(*this == other); }
  explicit operator bool() const { return impl; }

  bool operator!() const { return impl == nullptr; }
  const AbstractType &getAbstractType() const {
    return impl->getAbstractType();
  }
  TypeID getTypeID() const { return getAbstractType().getTypeID(); }
  BIRContext *getContext() const { return getAbstractType().getContext(); }

  template <template <typename T> class Trait>
  bool hasTrait() const {
    return getAbstractType().hasTrait<Trait>();
  }
  ImplType *getImpl() const { return impl; }

  void print(raw_ostream &os) const;
  LLVM_DUMP_METHOD void dump() const;

  /// Methods for supporting PointerLikeTypeTraits.
  const void *getAsOpaquePointer() const {
    return static_cast<const void *>(impl);
  }
  static Type getFromOpaquePointer(const void *pointer) {
    return Type(reinterpret_cast<ImplType *>(const_cast<void *>(pointer)));
  }

protected:
  ImplType *impl = nullptr;
};

inline raw_ostream &operator<<(raw_ostream &os, Type type) {
  type.print(os);
  return os;
}

inline llvm::hash_code hash_value(Type arg) {
  return llvm::hash_value(arg.getImpl());
}

namespace detail {
struct TypeUniquer {
  template <typename T, typename... Args>
  static T get(BIRContext *ctx, Args &&...args) {
    using Storage = typename T::ImplType;
    auto &uniquer = ctx->getTypeUniquer();
    TypeID id = T::getTypeID();
    auto initialize = [=](Storage *storage) {
      storage->abstractType = &ctx->getOrCreateAbstractType(
          id, [ctx] { return AbstractType::get<T>(ctx); });
    };
    if constexpr (std::is_same_v<Storage, TypeStorage>) {
      static_assert(sizeof...(Args) == 0, "singleton types have no parameters");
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

//===----------------------------------------------------------------------===//
// TypeTraitBase
//===----------------------------------------------------------------------===//

namespace TypeTrait {
/// This class represents the base of a type trait.
template <typename ConcreteType, template <typename> class TraitType>
using TraitBase = detail::StorageUserTraitBase<ConcreteType, TraitType>;
} // namespace TypeTrait

//===----------------------------------------------------------------------===//
// TypeInterface
//===----------------------------------------------------------------------===//

/// This class represents the base of a type interface. See the definition of
/// `mlir::detail::Interface` for requirements on the `Traits` type.
template <typename ConcreteType, typename Traits>
class TypeInterface
    : public mlir::detail::Interface<ConcreteType, Type, Traits, Type,
                                     TypeTrait::TraitBase> {
public:
  using Base = TypeInterface<ConcreteType, Traits>;
  using InterfaceBase = mlir::detail::Interface<ConcreteType, Type, Traits,
                                                Type, TypeTrait::TraitBase>;
  using InterfaceBase::InterfaceBase;

protected:
  /// Returns the impl interface instance for the given type.
  static typename InterfaceBase::Concept *getInterfaceFor(Type type) {
    return type.getAbstractType().getInterface<ConcreteType>();
  }

  /// Allow access to 'getInterfaceFor'.
  friend InterfaceBase;
};
} // namespace bir

namespace llvm {
template <>
struct DenseMapInfo<bir::Type> {
  static unsigned getHashValue(bir::Type val) { return bir::hash_value(val); }
  static bool isEqual(bir::Type lhs, bir::Type rhs) { return lhs == rhs; }
};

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
