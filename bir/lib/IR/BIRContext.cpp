//===- BIRContext.cpp - Context for binary analysis -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BIRContext.h"

using namespace bir;

struct Object::Class {
  explicit Class(TypeID typeID) : typeID(typeID) {}

  TypeID typeID;
  llvm::SmallDenseMap<TypeID, detail::InterfaceConcept *, 4> interfaces;
};

TypeID Object::getTypeID() const { return info->typeID; }

detail::InterfaceConcept *Object::lookupInterface(TypeID interfaceID) const {
  return info->interfaces.lookup(interfaceID);
}

BIRContext::BIRContext() = default;
BIRContext::~BIRContext() = default;

Object::Class *BIRContext::getOrCreateClass(TypeID typeID) {
  auto &info = classes[typeID];
  if (!info)
    info = std::make_unique<Object::Class>(typeID);
  return info.get();
}

void BIRContext::attachInterface(
    TypeID typeID, TypeID interfaceID,
    std::unique_ptr<detail::InterfaceConcept> model) {
  getOrCreateClass(typeID)->interfaces[interfaceID] = model.get();
  models.push_back(std::move(model));
}
