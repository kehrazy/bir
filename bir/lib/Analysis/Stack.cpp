//===- Stack.cpp - Recover stack-relative accesses ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/Stack.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/MathExtras.h"

using namespace bir;

namespace {
struct Address {
  SSAValue base = nullptr;
  int64_t displacement = 0;
};
} // namespace

/// Accept a chain of constant adjustments to one reaching value. A load
/// through memory cannot establish the identity of the address it returns.
static Address decompose(Value value) {
  int64_t offset = 0;
  while (Instruction *op = value.getOwner()) {
    if (auto load = dyn_cast<LoadOpInterface>(op)) {
      if (load.getSource().getOwner() || !op->getSSA())
        return {};
      return {op->getSSA().getRead(load.getSource()), offset};
    }
    auto adjustment = dyn_cast<OffsetOpInterface>(op);
    if (!adjustment)
      return {};
    auto [base, delta] = adjustment.getBaseAndOffset();
    if (!base || llvm::AddOverflow(offset, delta, offset))
      return {};
    value = base;
  }
  return {};
}

static std::optional<int64_t> adjust(std::optional<int64_t> base, int64_t delta,
                                     unsigned width) {
  int64_t result;
  if (!base || llvm::AddOverflow(*base, delta, result) ||
      !llvm::isIntN(width, result))
    return std::nullopt;
  return result;
}

StackAnalysis::StackAnalysis(const SSAInfo &ssa, HasStackInterface arch,
                             Value entry)
    : ssa(ssa), stackPointer(entry ? entry : arch.getStackPointer()) {
  if (!stackPointer || !ssa.getLiveIn(stackPointer))
    return;
  auto bits = dyn_cast<IntegerType>(stackPointer.getType());
  if (!bits)
    return;

  // Each definition changes at most twice, from unvisited to a constant
  // offset and then to unknown. This handles loop-carried adjustments and
  // preserves a frame pointer copied before the stack pointer changes.
  llvm::DenseMap<SSAValue, SmallVector<std::pair<SSAValue, int64_t>, 2>> users;
  SmallVector<SSAValue> worklist;
  auto merge = [&](SSAValue def, std::optional<int64_t> offset) {
    auto [it, inserted] = offsets.try_emplace(def, offset);
    if (!inserted) {
      if (!it->second || it->second == offset)
        return;
      it->second.reset();
    }
    worklist.push_back(def);
  };
  for (auto def : ssa.getDefinitions()) {
    if (def.getType() != bits)
      continue;
    for (const auto &use : def.getUses())
      if (use.getArgument())
        users[def].emplace_back(use.getArgument(), 0);
    if (isa<SSABlockArgument>(def))
      continue;
    if (def.isClobber()) {
      merge(def, std::nullopt);
      continue;
    }
    if (def == ssa.getLiveIn(stackPointer)) {
      merge(def, 0);
      continue;
    }
    if (auto store = dyn_cast_if_present<StoreOpInterface>(def.getOwner())) {
      auto [base, delta] = decompose(store.getSource());
      if (base) {
        users[base].emplace_back(def, delta);
        continue;
      }
    }
    merge(def, std::nullopt);
  }
  while (!worklist.empty()) {
    SSAValue def = worklist.pop_back_val();
    for (auto [user, delta] : users[def])
      merge(user, adjust(getOffset(def), delta, bits.getWidth()));
  }

  llvm::DenseMap<std::pair<int64_t, int64_t>, unsigned> ranges;
  for (auto &block : ssa.getGraph()) {
    for (auto *statement : block.getInstructions()) {
      for (auto &entry : ssa.getAccesses(statement)) {
        Value ref = entry.access.getReference();
        if (!ref)
          continue;
        auto deref = ref.getOwner<MemoryReferenceOpInterface>();
        if (!deref)
          continue;
        auto [base, delta] = decompose(deref.getAddress());
        if (!base)
          continue;
        auto offset = adjust(getOffset(base), delta, bits.getWidth());
        Type type = getElementTypeOrSelf(ref.getType());
        auto width = getBitWidth(type);
        if (!offset || !width || *width <= 0 || *width % 8 ||
            !adjust(offset, *width / 8, bits.getWidth()))
          continue;
        int64_t size = *width / 8;
        auto [it, inserted] =
            ranges.try_emplace({*offset, size}, objects.size());
        unsigned index = it->second;
        if (inserted)
          objects.push_back({index, *offset, size, type, false, {}});
        StackObject &object = objects[index];
        if (object.type != type)
          object.type = {};
        object.accesses.push_back(&entry);
        byReference[ref] = index;
      }
    }
  }

  // Sweep intervals in address order without changing discovery order.
  SmallVector<StackObject *> sorted;
  for (auto &object : objects)
    sorted.push_back(&object);
  llvm::sort(sorted, [](auto *a, auto *b) { return a->offset < b->offset; });
  StackObject *furthest = nullptr;
  for (auto *object : sorted) {
    if (furthest && object->offset < furthest->offset + furthest->size)
      object->overlaps = furthest->overlaps = true;
    if (!furthest ||
        object->offset + object->size > furthest->offset + furthest->size)
      furthest = object;
  }
}

const StackObject *StackAnalysis::getObject(Value reference) const {
  auto it = byReference.find(reference);
  return it == byReference.end() ? nullptr : &objects[it->second];
}

SmallVector<SSAOpResult, 2>
StackAnalysis::getReachingStores(const SSAAccess &read) const {
  if (read.access.getKind() != StorageAccess::Read)
    return {};
  const StackObject *object = getObject(read.access.getReference());
  if (!object || !object->hasUniqueType())
    return {};

  // Walk the existing memory chain. A disjoint write preserves the entire
  // object. Encountering a possible alias on even one edge loses the proof.
  llvm::SmallDenseSet<SSAValue, 8> visited;
  SmallVector<SSAValue> pending = {read.input};
  SmallVector<SSAOpResult, 2> stores;
  while (!pending.empty()) {
    SSAValue def = pending.pop_back_val();
    if (!visited.insert(def).second)
      continue;
    if (isa<SSABlockArgument>(def)) {
      llvm::append_range(pending, ssa.getReachingDefinitions(def));
      continue;
    }
    auto store = def.getOwner<StoreOpInterface>();
    if (!store || def.isClobber())
      return {};
    auto result = cast<SSAOpResult>(def);
    const auto &write = result.getAccess();
    const auto *destination = getObject(write.access.getReference());
    if (!destination || write.access.getReference() != store.getDestination())
      return {};
    // The overlap sweep guarantees that every other tracked range is
    // disjoint from an object with a unique type.
    if (destination == object)
      stores.push_back(result);
    else
      pending.push_back(write.input);
  }
  llvm::sort(stores, [](auto lhs, auto rhs) {
    return lhs.getVersion() < rhs.getVersion();
  });
  return stores;
}

void StackAnalysis::print(raw_ostream &os) const {
  for (auto &object : objects) {
    os << "stack[" << object.offset << ", " << object.offset + object.size
       << ")";
    if (object.type)
      os << " : " << object.type;
    else
      os << " mixed types";
    if (object.overlaps)
      os << " overlapping";
    os << '\n';
    for (auto *entry : object.accesses) {
      auto *op = entry->access.getOwner();
      os << "  ";
      if (auto loc = dyn_cast<ByteRangeLoc>(op->getLoc()))
        os << llvm::format_hex(loc.getOffset(), 0) << ' ';
      os << (entry->output ? "write" : "read");
      if (auto stores = getReachingStores(*entry); !stores.empty()) {
        os << " from ";
        llvm::interleaveComma(stores, os, [&](SSAOpResult store) {
          os << "mem." << store.getVersion();
        });
      }
      os << '\n';
    }
  }
}
