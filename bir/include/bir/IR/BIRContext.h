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
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include <memory>
#include <utility>

namespace bir {
/// Owns the classes used to interpret objects in one analysis.
class BIRContext {
public:
  BIRContext();
  ~BIRContext();

  /// Bind a caller-owned value without copying it or extending its lifetime.
  template <typename T>
  Object bind(T &value) {
    return Object(getOrCreateClass(TypeID::get<std::remove_const_t<T>>()),
                  std::addressof(value));
  }

  /// Install a model for all objects of its native type in this context.
  /// Subsequent casts see the new model. Existing interface views retain the
  /// model they were cast to, even if it has since been replaced.
  template <typename Model, typename T = typename Model::ObjectType,
            typename... Args>
  void attachInterface(Args &&...args) {
    using Interface = typename Model::Interface;
    static_assert(std::is_base_of_v<typename Interface::Concept, Model>);
    static_assert(std::is_same_v<typename Model::ObjectType, T> ||
                  std::is_same_v<typename Model::ObjectType, Object>);
    mlir::detail::InterfaceMap &interfaces = getInterfaceMap(TypeID::get<T>());
    using Slot = detail::InterfaceSlot<Interface>;
    if (!interfaces.contains(Interface::getInterfaceID()))
      interfaces.insertModels<Slot>();
    auto model = std::make_unique<Model>(std::forward<Args>(args)...);
    interfaces.lookup<Slot>()->model = model.get();
    models.push_back(std::move(model));
  }

private:
  Object::Class *getOrCreateClass(TypeID typeID);
  mlir::detail::InterfaceMap &getInterfaceMap(TypeID typeID);

  llvm::DenseMap<TypeID, std::unique_ptr<Object::Class>> classes;
  llvm::SmallVector<std::unique_ptr<detail::InterfaceConcept>> models;
};
} // namespace bir

#endif // BIR_IR_BIRCONTEXT_H
