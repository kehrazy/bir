//===- StorageUniquerSupport.h - Uniqued storage users ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_STORAGEUNIQUERSUPPORT_H
#define BIR_IR_STORAGEUNIQUERSUPPORT_H

#include "bir/IR/BIRContext.h"
#include "mlir/Support/StorageUniquer.h"

namespace bir {
class AsmParser;
class AsmPrinter;
class Attribute;

namespace detail {
template <typename T>
using has_mnemonic = decltype(T::getMnemonic());

void printDialectSymbol(AsmPrinter &printer, char prefix, StringRef name);

template <typename T>
using has_print =
    decltype(std::declval<T>().print(std::declval<AsmPrinter &>()));

template <typename T, typename Base>
constexpr auto getPrintAssemblyFn() -> void (*)(Base, AsmPrinter &) {
  if constexpr (llvm::is_detected<has_mnemonic, T>::value ||
                llvm::is_detected<has_print, T>::value) {
    return [](Base value, AsmPrinter &printer) {
      if constexpr (llvm::is_detected<has_mnemonic, T>::value) {
        if constexpr (!T::dialectName.empty())
          printDialectSymbol(
              printer, std::is_same_v<Base, Attribute> ? '#' : '!', T::name);
      }
      if constexpr (llvm::is_detected<has_print, T>::value)
        cast<T>(value).print(printer);
    };
  }
  return nullptr;
}

//===----------------------------------------------------------------------===//
// StorageUserTraitBase
//===----------------------------------------------------------------------===//

/// Helper class for implementing traits for storage classes. Clients are not
/// expected to interact with this directly, so its members are all protected.
template <typename ConcreteType, template <typename> class TraitType>
class StorageUserTraitBase {
protected:
  /// Return the derived instance.
  ConcreteType getInstance() const {
    // We have to cast up to the trait type, then to the concrete type because
    // the concrete type will multiply derive from the (content free) TraitBase
    // class, and we need to be able to disambiguate the path for the C++
    // compiler.
    auto *trait = static_cast<const TraitType<ConcreteType> *>(this);
    return *static_cast<const ConcreteType *>(trait);
  }
};

/// Utility class for implementing users of storage classes uniqued by a
/// StorageUniquer. Clients are not expected to interact with this class
/// directly.
template <typename ConcreteT, typename BaseT, typename StorageT,
          typename UniquerT, template <typename T> class... Traits>
class StorageUserBase : public BaseT, public Traits<ConcreteT>... {
public:
  using BaseT::BaseT;

  /// Utility declarations for the concrete attribute class.
  using Base = StorageUserBase<ConcreteT, BaseT, StorageT, UniquerT, Traits...>;
  using ImplType = StorageT;
  using HasTraitFn = bool (*)(TypeID);

  /// Return a unique identifier for the concrete type.
  static TypeID getTypeID() { return TypeID::get<ConcreteT>(); }

  /// Provide an implementation of 'classof' that compares the type id of the
  /// provided value with that of the concrete type.
  template <typename T>
  static bool classof(T val) {
    static_assert(std::is_convertible<ConcreteT, T>::value,
                  "casting from a non-convertible type");
    return val.getTypeID() == getTypeID();
  }

  static HasTraitFn getHasTraitFn() {
    return [](TypeID id) { return ((id == TypeID::get<Traits>()) || ...); };
  }

  static mlir::detail::InterfaceMap getInterfaceMap() {
    return mlir::detail::InterfaceMap::get<Traits<ConcreteT>...>();
  }

  template <typename... Args>
  static ConcreteT get(BIRContext *ctx, Args &&...args) {
    return UniquerT::template get<ConcreteT>(ctx, std::forward<Args>(args)...);
  }

  /// Get an instance of the concrete type from a void pointer.
  static ConcreteT getFromOpaquePointer(const void *ptr) {
    return ConcreteT(static_cast<const typename BaseT::ImplType *>(ptr));
  }

  /// Utility for easy access to the storage instance.
  ImplType *getImpl() const { return static_cast<ImplType *>(this->impl); }
};
} // namespace detail
} // namespace bir

#endif // BIR_IR_STORAGEUNIQUERSUPPORT_H
