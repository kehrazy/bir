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
class Attribute;
class StringAttr;
namespace detail {
struct AttributeUniquer;
} // namespace detail

/// Information shared by all instances of an attribute class in one context.
class AbstractAttribute {
public:
  using HasTraitFn = bool (*)(TypeID);
  using PrintAssemblyFn = void (*)(Attribute, AsmPrinter &);

  template <typename T>
  static AbstractAttribute get(BIRContext *context) {
    return AbstractAttribute(context, T::getTypeID(), T::getHasTraitFn(),
                             T::getInterfaceMap(),
                             detail::getPrintAssemblyFn<T, Attribute>());
  }

  AbstractAttribute(BIRContext *context, TypeID typeID, HasTraitFn hasTrait,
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

using AttributeStorageAllocator = mlir::StorageUniquer::StorageAllocator;
class AttributeStorage : public mlir::StorageUniquer::BaseStorage {
public:
  const AbstractAttribute &getAbstractAttribute() const {
    return *abstractAttribute;
  }

private:
  const AbstractAttribute *abstractAttribute;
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
  const AbstractAttribute &getAbstractAttribute() const {
    return impl->getAbstractAttribute();
  }
  TypeID getTypeID() const { return getAbstractAttribute().getTypeID(); }
  BIRContext *getContext() const { return getAbstractAttribute().getContext(); }

  template <template <typename T> class Trait>
  bool hasTrait() const {
    return getAbstractAttribute().hasTrait<Trait>();
  }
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

//===----------------------------------------------------------------------===//
// NamedAttribute
//===----------------------------------------------------------------------===//

/// NamedAttribute represents a combination of a name and an Attribute value.
class NamedAttribute {
public:
  NamedAttribute(StringAttr name, Attribute value);
  NamedAttribute(StringRef name, Attribute value);

  /// Return the name of the attribute.
  StringAttr getName() const;

  /// Return the value of the attribute.
  Attribute getValue() const { return value; }

  /// Set the name of this attribute.
  void setName(StringAttr newName);

  /// Set the value of this attribute.
  void setValue(Attribute newValue) {
    assert(newValue && "expected valid attribute value");
    value = newValue;
  }

  /// Compare this attribute to the provided attribute, ordering by name.
  bool operator<(const NamedAttribute &rhs) const;
  /// Compare this attribute to the provided string, ordering by name.
  bool operator<(StringRef rhs) const;

  bool operator==(const NamedAttribute &rhs) const {
    return name == rhs.name && value == rhs.value;
  }
  bool operator!=(const NamedAttribute &rhs) const { return !(*this == rhs); }

private:
  /// Allow access to internals to enable hashing.
  friend ::llvm::hash_code hash_value(const NamedAttribute &arg);
  /// The name of the attribute. This is represented as a StringAttr, but
  /// type-erased to Attribute in the field.
  Attribute name;
  /// The value of the attribute.
  Attribute value;
};

inline ::llvm::hash_code hash_value(const NamedAttribute &arg) {
  return llvm::hash_combine(arg.name, arg.value);
}

namespace detail {
struct AttributeUniquer {
  template <typename T, typename... Args>
  static T get(BIRContext *ctx, Args &&...args) {
    using Storage = typename T::ImplType;
    auto &uniquer = ctx->getAttributeUniquer();
    TypeID id = T::getTypeID();
    auto initialize = [=](Storage *storage) {
      storage->abstractAttribute = &ctx->getOrCreateAbstractAttribute(
          id, [ctx] { return AbstractAttribute::get<T>(ctx); });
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

//===----------------------------------------------------------------------===//
// AttributeTraitBase
//===----------------------------------------------------------------------===//

namespace AttributeTrait {
/// This class represents the base of an attribute trait.
template <typename ConcreteType, template <typename> class TraitType>
using TraitBase = detail::StorageUserTraitBase<ConcreteType, TraitType>;
} // namespace AttributeTrait

//===----------------------------------------------------------------------===//
// AttributeInterface
//===----------------------------------------------------------------------===//

/// This class represents the base of an attribute interface. See the definition
/// of `mlir::detail::Interface` for requirements on the `Traits` type.
template <typename ConcreteType, typename Traits>
class AttributeInterface
    : public mlir::detail::Interface<ConcreteType, Attribute, Traits, Attribute,
                                     AttributeTrait::TraitBase> {
public:
  using Base = AttributeInterface<ConcreteType, Traits>;
  using InterfaceBase =
      mlir::detail::Interface<ConcreteType, Attribute, Traits, Attribute,
                              AttributeTrait::TraitBase>;
  using InterfaceBase::InterfaceBase;

protected:
  /// Returns the impl interface instance for the given type.
  static typename InterfaceBase::Concept *getInterfaceFor(Attribute attr) {
    return attr.getAbstractAttribute().getInterface<ConcreteType>();
  }

  /// Allow access to 'getInterfaceFor'.
  friend InterfaceBase;
};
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
