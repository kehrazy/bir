//===- SideEffectInterfaces.cpp - Side effect interfaces ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/SideEffectInterfaces.h"

using namespace bir;
using namespace bir::SideEffects;

FailureOr<bool>
Resource::checkSubresourceOf(const Resource *other,
                             std::optional<Location> loc) const {
  llvm::SmallPtrSet<const Resource *, 4> visited;
  bool found = false;
  for (const Resource *r = this; r;) {
    if (!visited.insert(r).second) {
      if (loc)
        emitError(*loc) << "cycle in resource hierarchy at '" << r->getName()
                        << "'";
      return failure();
    }
    const Resource *parent = r->getParent();
    if (parent && r->isAddressable() && !parent->isAddressable()) {
      if (loc)
        emitError(*loc) << "addressable resource '" << r->getName()
                        << "' has non-addressable parent '" << parent->getName()
                        << "'";
      return failure();
    }
    found |= r == other;
    r = parent;
  }
  return found;
}

LogicalResult Resource::verify(Location loc) const {
  return checkSubresourceOf(this, loc);
}

bool Resource::isSubresourceOf(const Resource *other) const {
  return checkSubresourceOf(other, std::nullopt).value_or(false);
}

bool Resource::isDisjointFrom(const Resource *other) const {
  return !checkSubresourceOf(other, std::nullopt).value_or(true) &&
         !other->checkSubresourceOf(this, std::nullopt).value_or(true);
}

LogicalResult bir::detail::verifyMemoryEffectOpInterface(Instruction *inst) {
  SmallVector<MemoryEffects::EffectInstance> effects;
  cast<MemoryEffectOpInterface>(inst).getEffects(effects);
  for (const auto &effect : effects)
    if (failed(effect.verify(inst->getLoc())))
      return failure();
  return success();
}

std::optional<SmallVector<MemoryEffects::EffectInstance>>
bir::getEffectsRecursively(Instruction *root) {
  SmallVector<MemoryEffects::EffectInstance> effects;
  SmallVector<Instruction *> worklist(1, root);
  while (!worklist.empty()) {
    Instruction *op = worklist.pop_back_val();
    bool recursive = op->hasTrait<OpTrait::HasRecursiveMemoryEffects>();
    if (recursive)
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (Instruction &nested : block)
            worklist.push_back(&nested);
    if (auto iface = dyn_cast<MemoryEffectOpInterface>(op))
      iface.getEffects(effects);
    else if (!recursive)
      return std::nullopt;
  }
  return effects;
}

bool MemoryEffects::Effect::classof(const SideEffects::Effect *effect) {
  return isa<Allocate, Free, Read, Write>(effect);
}

#include "bir/Interfaces/SideEffectInterfaces.cpp.inc"
