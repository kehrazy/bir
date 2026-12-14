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
  mlir::detail::InterfaceMap interfaceMap;
};

TypeID Object::getTypeID() const { return info->typeID; }

const mlir::detail::InterfaceMap &Object::getInterfaceMap() const {
  return info->interfaceMap;
}

BIRContext::BIRContext() = default;
BIRContext::~BIRContext() = default;

Object::Class *BIRContext::getOrCreateClass(TypeID typeID) {
  auto &info = classes[typeID];
  if (!info)
    info = std::make_unique<Object::Class>(typeID);
  return info.get();
}

mlir::detail::InterfaceMap &BIRContext::getInterfaceMap(TypeID typeID) {
  return getOrCreateClass(typeID)->interfaceMap;
}
