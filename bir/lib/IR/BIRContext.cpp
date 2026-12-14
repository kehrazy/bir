//===- BIRContext.cpp - Context for binary analysis -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BIRContext.h"
#include "bir/IR/Expression.h"
#include "bir/IR/Instruction.h"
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
  AbstractObject(BIRContext *context, TypeID typeID)
      : context(context), typeID(typeID) {}

  BIRContext *context;
  TypeID typeID;
  mlir::detail::InterfaceMap interfaceMap;
  InstructionName::Impl *instruction = nullptr;
};

struct InstructionName::Impl {
  Impl(AbstractObject &object, StringRef name, HasTraitFn hasTrait,
       InterfaceMap interfaces)
      : object(object), name(name), hasTrait(hasTrait),
        interfaces(std::move(interfaces)) {}

  AbstractObject &object;
  StringRef name;
  HasTraitFn hasTrait;
  InterfaceMap interfaces;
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
  llvm::SmallVector<Instruction *, 0> resultOwners;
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
    info = create<AbstractObject>(this, typeID);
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

//===----------------------------------------------------------------------===//
// InstructionName
//===----------------------------------------------------------------------===//

InstructionName InstructionName::get(BIRContext *context, TypeID typeID,
                                     StringRef name, HasTraitFn hasTrait,
                                     InterfaceMap (*getInterfaces)()) {
  AbstractObject *object = context->getOrCreateAbstractObject(typeID);
  if (!object->instruction)
    object->instruction =
        context->create<Impl>(*object, name, hasTrait, getInterfaces());
  return InstructionName(object->instruction);
}

BIRContext *InstructionName::getContext() const { return impl->object.context; }
TypeID InstructionName::getTypeID() const { return impl->object.typeID; }
StringRef InstructionName::getStringRef() const { return impl->name; }
bool InstructionName::hasTrait(TypeID id) const { return impl->hasTrait(id); }

const InstructionName::InterfaceMap &InstructionName::getInterfaceMap() const {
  return impl->interfaces;
}

const InstructionName::InterfaceMap &InstructionName::getExtensions() const {
  return impl->object.interfaceMap;
}

uint32_t BIRContext::registerResults(Instruction *inst) {
  if (inst->getNumResults() > UINT32_MAX - impl->resultOwners.size())
    llvm::report_fatal_error("exhausted instruction operand indices");
  uint32_t first = impl->resultOwners.size();
  impl->resultOwners.append(inst->getNumResults(), inst);
  return first;
}

Instruction *BIRContext::getResultOwner(uint32_t slot) const {
  return impl->resultOwners[slot];
}
