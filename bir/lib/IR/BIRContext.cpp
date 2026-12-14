//===- BIRContext.cpp - Context for binary analysis -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BIRContext.h"
#include "bir/IR/Architecture.h"
#include "bir/IR/Attributes.h"
#include "bir/IR/Diagnostics.h"
#include "bir/IR/Instruction.h"
#include "mlir/Support/StorageUniquer.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/Allocator.h"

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

class BIRContextImpl {
public:
  struct Destructor {
    void *object;
    void (*destroy)(void *);
  };

  llvm::BumpPtrAllocator allocator;
  DiagnosticEngine diagEngine;
  mlir::StorageUniquer typeUniquer;
  mlir::StorageUniquer attributeUniquer;
  using ArchitectureKey = std::pair<TypeID, ArrayRef<unsigned>>;
  llvm::DenseMap<ArchitectureKey, std::unique_ptr<Architecture>>
      loadedArchitectures;
  llvm::DenseMap<TypeID, AbstractAttribute *> registeredAttributes;
  llvm::DenseMap<TypeID, AbstractType *> registeredTypes;
  llvm::DenseMap<TypeID, AbstractObject *> registeredObjects;
  llvm::StringMap<InstructionName::Impl *> registeredOperationsByName;
  llvm::StringMap<InstructionName::Impl *> unregisteredOperationsByName;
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

DiagnosticEngine &BIRContext::getDiagEngine() { return impl->diagEngine; }

mlir::StorageUniquer &BIRContext::getAttributeUniquer() {
  return impl->attributeUniquer;
}

mlir::StorageUniquer &BIRContext::getTypeUniquer() { return impl->typeUniquer; }

Architecture *
BIRContext::getLoadedArchitecture(TypeID typeID,
                                  const llvm::FoldingSetNodeID &id) const {
  auto it = impl->loadedArchitectures.find({typeID, id.getRef()});
  return it == impl->loadedArchitectures.end() ? nullptr : it->second.get();
}

Architecture *BIRContext::getOrLoadArchitecture(
    TypeID typeID, const llvm::FoldingSetNodeID &id,
    llvm::function_ref<std::unique_ptr<Architecture>()> ctor) {
  auto &loaded = impl->loadedArchitectures;
  if (auto it = loaded.find({typeID, id.getRef()}); it != loaded.end()) {
    if (!it->second)
      emitError(UnknownLoc::get(this), "recursive architecture initialization");
    return it->second.get();
  }

  // The constructor may load other architectures and rehash the table.
  BIRContextImpl::ArchitectureKey key{typeID, id.Intern(impl->allocator)};
  loaded.try_emplace(key);
  auto arch = ctor();
  assert(arch->getTypeID() == typeID && arch->getContext() == this &&
         "invalid architecture registration");
  return (loaded[key] = std::move(arch)).get();
}

const AbstractAttribute &BIRContext::getOrCreateAbstractAttribute(
    TypeID id, llvm::function_ref<AbstractAttribute()> ctor) {
  auto *&info = impl->registeredAttributes[id];
  if (!info)
    info = create<AbstractAttribute>(ctor());
  return *info;
}

const AbstractType &
BIRContext::getOrCreateAbstractType(TypeID id,
                                    llvm::function_ref<AbstractType()> ctor) {
  auto *&info = impl->registeredTypes[id];
  if (!info)
    info = create<AbstractType>(ctor());
  return *info;
}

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

//===----------------------------------------------------------------------===//
// InstructionName
//===----------------------------------------------------------------------===//

std::optional<InstructionName> InstructionName::lookup(StringRef name,
                                                       BIRContext *context) {
  auto &impl = *context->impl;
  auto it = impl.registeredOperationsByName.find(name);
  if (it != impl.registeredOperationsByName.end())
    return InstructionName(it->second);
  return std::nullopt;
}

InstructionName::InstructionName(StringRef name, BIRContext *context) {
  if (auto registered = lookup(name, context)) {
    impl = registered->impl;
    return;
  }
  BIRContextImpl &ctxImpl = *context->impl;
  auto [it, inserted] = ctxImpl.unregisteredOperationsByName.try_emplace(name);
  if (inserted) {
    auto *object = context->getOrCreateAbstractObject(TypeID::get<void>());
    it->second = context->create<UnregisteredOpModel>(*object, it->getKey(),
                                                      InterfaceMap());
  }
  impl = it->second;
}

void InstructionName::registerOperation(BIRContext *context, Impl *impl) {
  if (!context->impl->registeredOperationsByName.try_emplace(impl->name, impl)
           .second)
    emitError(UnknownLoc::get(context))
        << "operation '" << impl->name << "' is already registered";
}

InstructionName::Impl *&InstructionName::getImpl(AbstractObject &object) {
  return object.instruction;
}

BIRContext *InstructionName::getContext() const { return impl->object.context; }
TypeID InstructionName::getTypeID() const { return impl->object.typeID; }
StringRef InstructionName::getStringRef() const { return impl->name; }

const InstructionName::InterfaceMap &InstructionName::getExtensions() const {
  return impl->object.interfaceMap;
}

llvm::unique_function<InFlightDiagnostic()>
bir::detail::getDefaultDiagnosticEmitFn(BIRContext *ctx) {
  return [ctx] { return emitError(UnknownLoc::get(ctx)); };
}
llvm::unique_function<InFlightDiagnostic()>
bir::detail::getDefaultDiagnosticEmitFn(const Location &loc) {
  return [=] { return emitError(loc); };
}
