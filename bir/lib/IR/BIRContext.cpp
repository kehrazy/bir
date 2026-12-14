//===- BIRContext.cpp - Context for binary analysis -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BIRContext.h"
#include "bir/IR/Expression.h"
#include "mlir/Support/StorageUniquer.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/ErrorHandling.h"

using namespace bir;

namespace bir {
/// Information shared by all objects of a given native type in one context.
class AbstractObject {
public:
  explicit AbstractObject(TypeID typeID) : typeID(typeID) {}

  const TypeID typeID;
  mlir::detail::InterfaceMap interfaceMap;
};

class BIRContextImpl {
public:
  struct Destructor {
    void *object;
    void (*destroy)(void *);
  };

  llvm::BumpPtrAllocator allocator;
  mlir::StorageUniquer typeUniquer;
  llvm::DenseMap<TypeID, AbstractObject *> registeredObjects;
  llvm::SmallVector<Object, 0> expressions;
  llvm::SmallVector<Destructor, 0> destructors;
};
} // namespace bir

TypeID Object::getTypeID() const { return info->typeID; }

const mlir::detail::InterfaceMap &Object::getInterfaceMap() const {
  return info->interfaceMap;
}

BIRContext::BIRContext() : impl(std::make_unique<BIRContextImpl>()) {}

BIRContext::~BIRContext() {
  for (auto &entry : llvm::reverse(impl->destructors))
    entry.destroy(entry.object);
}

mlir::StorageUniquer &BIRContext::getTypeUniquer() { return impl->typeUniquer; }

AbstractObject *BIRContext::getOrCreateAbstractObject(TypeID typeID) {
  auto &info = impl->registeredObjects[typeID];
  if (!info)
    info = create<AbstractObject>(typeID);
  return info;
}

mlir::detail::InterfaceMap &BIRContext::getInterfaceMap(TypeID typeID) {
  return getOrCreateAbstractObject(typeID)->interfaceMap;
}

void *BIRContext::allocate(size_t size, size_t alignment) {
  return impl->allocator.Allocate(size, alignment);
}

void BIRContext::addDestructor(void *object, void (*destroy)(void *)) {
  impl->destructors.push_back({object, destroy});
}

Expr BIRContext::appendExpression(Object object) {
  if (impl->expressions.size() == UINT32_MAX)
    llvm::report_fatal_error("exhausted expression indices");
  Operand operand(static_cast<uint32_t>(impl->expressions.size()));
  impl->expressions.push_back(object);
  return Expr(this, operand);
}

Object Expr::getObject() const {
  return context->impl->expressions[operand.index];
}
