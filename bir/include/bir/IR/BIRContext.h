//===- BIRContext.h - Context for binary analysis ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BIRCONTEXT_H
#define BIR_IR_BIRCONTEXT_H

#include "bir/IR/Object.h"
#include "llvm/ADT/FoldingSet.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include <memory>
#include <new>
#include <utility>

namespace mlir {
class StorageUniquer;
} // namespace mlir

namespace bir {
class AbstractAttribute;
class AbstractType;
class Architecture;
namespace detail {
struct AttributeUniquer;
struct TypeUniquer;
} // namespace detail
class BIRContextImpl;
class DiagnosticEngine;
class Instruction;

/// Owns the classes used to interpret objects in one analysis.
class BIRContext {
public:
  BIRContext();
  ~BIRContext();

  DiagnosticEngine &getDiagEngine();
  mlir::StorageUniquer &getAttributeUniquer();
  mlir::StorageUniquer &getTypeUniquer();

  /// Look up the exact architecture configuration without constructing it.
  template <typename T, typename... Args>
  T *getLoadedArchitecture(const Args &...args) const {
    llvm::FoldingSetNodeID id;
    T::profile(id, args...);
    return static_cast<T *>(getLoadedArchitecture(TypeID::get<T>(), id));
  }

  /// Each architecture configuration has its own state and values in this
  /// context.
  template <typename T, typename... Args>
  T *getOrLoadArchitecture(Args &&...args) {
    llvm::FoldingSetNodeID id;
    T::profile(id, args...);
    return static_cast<T *>(getOrLoadArchitecture(TypeID::get<T>(), id, [&] {
      auto arch = std::make_unique<T>(this, std::forward<Args>(args)...);
      arch->object = bind(*arch);
      T::Interfaces::template registerModels<T>(*this, arch->object);
      return arch;
    }));
  }

  /// Bind a caller-owned value without copying it or extending its lifetime.
  template <typename T>
  Object bind(T &value) {
    return Object(
        getOrCreateAbstractObject(TypeID::get<std::remove_const_t<T>>()),
        std::addressof(value));
  }

  /// Construct a native object whose lifetime is tied to this context.
  template <typename T, typename... Args>
  Object own(Args &&...args) {
    return bind(*create<T>(std::forward<Args>(args)...));
  }

  /// Install a model for all objects of its native type in this context.
  /// Subsequent casts see the new model. Existing interface views retain the
  /// model they were cast to, even if it has since been replaced.
  template <typename Model, typename T = typename Model::ConcreteEntity,
            typename... Args>
  void attachInterface(Args &&...args) {
    using Interface = typename Model::Interface;
    static_assert(std::is_base_of_v<typename Interface::Concept, Model>);
    static_assert(std::is_same_v<typename Model::ConcreteEntity, T> ||
                  std::is_same_v<typename Model::ConcreteEntity, Object>);
    mlir::detail::InterfaceMap &interfaces = getInterfaceMap(TypeID::get<T>());
    using Slot = detail::InterfaceSlot<Interface>;
    if (!interfaces.contains(Interface::getInterfaceID()))
      interfaces.insertModels<Slot>();
    interfaces.lookup<Slot>()->model =
        create<Model>(std::forward<Args>(args)...);
  }

private:
  friend struct detail::AttributeUniquer;
  friend struct detail::TypeUniquer;
  friend class Instruction;
  friend class InstructionName;
  friend class Value;

  Architecture *getLoadedArchitecture(TypeID typeID,
                                      const llvm::FoldingSetNodeID &id) const;
  Architecture *getOrLoadArchitecture(
      TypeID typeID, const llvm::FoldingSetNodeID &id,
      llvm::function_ref<std::unique_ptr<Architecture>()> ctor);
  const AbstractAttribute &
  getOrCreateAbstractAttribute(TypeID id,
                               llvm::function_ref<AbstractAttribute()> ctor);
  const AbstractType &
  getOrCreateAbstractType(TypeID id, llvm::function_ref<AbstractType()> ctor);
  AbstractObject *getOrCreateAbstractObject(TypeID typeID);
  mlir::detail::InterfaceMap &getInterfaceMap(TypeID typeID);

  template <typename T, typename... Args>
  T *create(Args &&...args) {
    auto *object =
        ::new (allocate(sizeof(T), alignof(T))) T(std::forward<Args>(args)...);
    if constexpr (!std::is_trivially_destructible_v<T>)
      addDestructor(object,
                    [](void *ptr) { std::destroy_at(static_cast<T *>(ptr)); });
    return object;
  }

  void *allocate(size_t size, size_t alignment);
  void addDestructor(void *object, void (*destroy)(void *));

  const std::unique_ptr<BIRContextImpl> impl;
};
} // namespace bir

#endif // BIR_IR_BIRCONTEXT_H
