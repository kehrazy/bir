//===- SSA.cpp - Pruned SSA construction ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/SSA.h"
#include "bir/Interfaces/ArchitectureInterfaces.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/Support/GenericIteratedDominanceFrontier.h"

using namespace bir;

namespace bir::detail {
/// Store the operand list and result handles in one allocation. Expressions
/// without storage effects in the same statement can share an empty header.
struct SSAOpStorage final
    : private llvm::TrailingObjects<SSAOpStorage, SSAOperand, SSAOpResult> {
  friend TrailingObjects;
  SSAInfo *info;
  Instruction *statement;
  ArrayRef<SSAAccess> accesses;
  unsigned numOperands = 0, numResults = 0;

  size_t numTrailingObjects(OverloadToken<SSAOperand>) const {
    return numOperands;
  }
  ArrayRef<SSAOperand> getOperands() const {
    return {getTrailingObjects<SSAOperand>(), numOperands};
  }
  ArrayRef<SSAOpResult> getResults() const {
    return {getTrailingObjects<SSAOpResult>(), numResults};
  }

  static SSAOpStorage *create(llvm::BumpPtrAllocator &allocator, SSAInfo *info,
                              Instruction *statement,
                              ArrayRef<SSAAccess> effects) {
    unsigned inputs = 0, outputs = 0;
    for (auto &effect : effects) {
      inputs += bool(effect.input);
      outputs += bool(effect.output);
    }
    size_t bytes = totalSizeToAlloc<SSAOperand, SSAOpResult>(inputs, outputs);
    auto *data =
        new (allocator.Allocate(bytes, alignof(SSAOpStorage))) SSAOpStorage;
    data->info = info;
    data->statement = statement;
    data->accesses = effects;
    for (auto &effect : effects)
      if (effect.input)
        new (data->getTrailingObjects<SSAOperand>() + data->numOperands++)
            SSAOperand(effect);
    for (auto &effect : effects)
      if (effect.output)
        new (data->getTrailingObjects<SSAOpResult>() + data->numResults++)
            SSAOpResult(cast<SSAOpResult>(effect.output));
    return data;
  }
};
} // namespace bir::detail

namespace {
struct Overlap {
  Value storage;
  std::optional<StorageAccess::Alias> update;
};

/// The architecture supplies pairwise overlaps. Only a fixed integer
/// layout justifies dropping a dependency on an earlier definition.
static std::optional<StorageAccess::Alias> getUpdate(StorageAlias src,
                                                     StorageAlias dst) {
  if (!src.offset || !dst.offset)
    return std::nullopt;
  auto source = dyn_cast<IntegerType>(src.value.getType());
  auto dest = dyn_cast<IntegerType>(dst.value.getType());
  if (!source || !dest)
    return std::nullopt;
  unsigned first = std::max(*src.offset, *dst.offset);
  unsigned from = first - *src.offset, to = first - *dst.offset;
  if (from >= source.getWidth() || to >= dest.getWidth())
    return std::nullopt;
  unsigned width = std::min(source.getWidth() - from, dest.getWidth() - to);
  if (to && src.zeroExtend && width < dest.getWidth() - to)
    return std::nullopt;
  bool preserve = to || (!src.zeroExtend && width < dest.getWidth());
  return StorageAccess::Alias{src.value, from, to, width, preserve};
}

struct Liveness {
  llvm::SmallPtrSet<CFGBlock *, 8> definitions;
  llvm::SmallPtrSet<CFGBlock *, 8> liveIn;
  SmallVector<Overlap, 0> aliases;
  unsigned version = 0;
};
} // namespace

SSAInfo::SSAInfo(ControlFlowGraph &graph, DominatorTree &tree,
                 Object architecture, ArrayRef<Value> liveOuts)
    : architecture(architecture), storage(graph, tree, liveOuts, architecture) {
  if (graph.empty())
    return;

  // Discover the complete set of storage locations first. An opaque
  // operation may affect a location whose first explicit read comes later.
  llvm::MapVector<Value, Liveness> locations;
  for (auto &block : graph)
    for (auto *statement : block.getInstructions())
      for (const StorageAccess &access : storage.getAccesses(statement))
        locations[access.getStorage()];

  // Restrict alias groups to the inputs observed in this stream. Two
  // overlapping groups need not form a single equivalence class.
  if (auto model = dyn_cast_if_present<StorageAliasInterface>(architecture)) {
    model.getStorageAliases([&](ArrayRef<StorageAlias> group) {
      for (StorageAlias key : group) {
        auto it = locations.find(key.value);
        if (it == locations.end())
          continue;
        auto &aliases = it->second.aliases;
        for (StorageAlias other : group) {
          if (other.value == key.value || !locations.contains(other.value))
            continue;
          if (llvm::none_of(aliases, [&](const Overlap &alias) {
                return alias.storage == other.value;
              }))
            aliases.push_back({other.value, getUpdate(key, other)});
        }
      }
    });
  }

  SmallVector<SSAAccess> entries;
  for (auto &block : graph) {
    for (auto *statement : block.getInstructions()) {
      entries.clear();
      auto record = [&](StorageAccess access) {
        Value key = access.getStorage();
        Liveness &state = locations[key];
        if (access.readsStorage() && !state.definitions.contains(&block))
          state.liveIn.insert(&block);
        if (access.getKind() != StorageAccess::Read)
          state.definitions.insert(&block);
        entries.push_back({access, {}, {}});
      };
      for (const StorageAccess &access : storage.getAccesses(statement)) {
        if (access.getKind() != StorageAccess::Unknown) {
          record(access);
          if (access.getKind() == StorageAccess::Write) {
            for (const auto &alias : locations[access.getStorage()].aliases) {
              if (alias.update)
                record({access.getOwner(), alias.storage, *alias.update,
                        allocator});
              else
                record({StorageAccess::Unknown, access.getOwner(),
                        alias.storage, allocator});
            }
          }
          continue;
        }
        for (auto &entry : locations)
          record({StorageAccess::Unknown, access.getOwner(), entry.first,
                  allocator});
      }
      if (!entries.empty()) {
        auto *data = allocator.Allocate<SSAAccess>(entries.size());
        std::uninitialized_copy(entries.begin(), entries.end(), data);
        accesses[statement] = {data, entries.size()};
      }
    }
  }

  using Impl = detail::SSAValueImpl;
  auto create = [&](Impl::Kind kind, Value key, Impl::Owner owner,
                    unsigned number, unsigned version) {
    auto *value =
        new (values.Allocate()) Impl(kind, key, owner, number, version);
    definitions.emplace_back(value);
    return value;
  };
  llvm::DenseMap<CFGBlock *, SmallVector<Value, 2>> required;
  for (auto &[key, state] : locations) {
    liveIns[key] = create(Impl::LiveIn, key, {}, 0, 0);
    if (state.definitions.empty() || state.liveIn.empty())
      continue;

    // Propagate upward-exposed reads backwards until the first definition.
    SmallVector<CFGBlock *> worklist(state.liveIn.begin(), state.liveIn.end());
    while (!worklist.empty())
      for (auto *pred : worklist.pop_back_val()->getPredecessors())
        if (!state.definitions.contains(pred) &&
            state.liveIn.insert(pred).second)
          worklist.push_back(pred);

    llvm::IDFCalculatorBase<CFGBlock, false> frontier(tree);
    frontier.setDefiningBlocks(state.definitions);
    frontier.setLiveInBlocks(state.liveIn);
    SmallVector<CFGBlock *> joins;
    frontier.calculate(joins);
    for (CFGBlock *join : joins)
      required[join].push_back(key);
  }

  // Number definitions in program order, independent of dominator traversal.
  for (auto &block : graph) {
    if (auto it = required.find(&block); it != required.end()) {
      ArrayRef<Value> keys = it->second;
      auto *args = allocator.Allocate<SSABlockArgument>(keys.size());
      for (auto [index, key] : llvm::enumerate(keys))
        new (args + index) SSABlockArgument(create(
            Impl::BlockArgument, key, &block, index, ++locations[key].version));
      block.arguments = {args, keys.size()};
    }
    for (auto *statement : block.getInstructions()) {
      auto it = accesses.find(statement);
      if (it == accesses.end())
        continue;
      Instruction *owner = nullptr;
      unsigned number = 0;
      for (auto &entry : it->second) {
        auto access = entry.access;
        if (access.getKind() == StorageAccess::Read)
          continue;
        Value key = access.getStorage();
        if (owner != access.getOwner()) {
          owner = access.getOwner();
          number = 0;
        }
        auto kind = access.getKind() == StorageAccess::Write ? Impl::Result
                                                             : Impl::Clobber;
        entry.output =
            create(kind, key, &entry, number++, ++locations[key].version);
      }
    }
  }

  rename(tree);
  for (auto &block : graph)
    for (auto *statement : block.getInstructions())
      attach(statement);
}

void SSAInfo::attach(Instruction *statement) {
  using Storage = detail::SSAOpStorage;
  Storage *empty = nullptr;
  auto effects = getAccesses(statement);
  for (auto *op : storage.getExpressions(statement)) {
    auto group = effects.take_while(
        [&](auto &entry) { return entry.access.getOwner() == op; });
    effects = effects.drop_front(group.size());
    if (!storage.getStatement(op))
      continue;
    assert(!op->ssa && "instruction already has an SSA view");
    if (group.empty()) {
      if (!empty)
        empty = Storage::create(allocator, this, statement, {});
      op->ssa = empty;
      continue;
    }
    op->ssa = Storage::create(allocator, this, statement, group);
    // Single-input operations read their one operand directly. Index only
    // operations with multiple inputs, including opaque clobbers.
    if (op->ssa->numOperands > 1)
      for (auto &use : op->ssa->getOperands())
        reads.try_emplace({op, use.get().getStorage()}, use.get());
  }
}

SSAInfo::~SSAInfo() {
  assert(!mil && "destroy the MIL view before its SSA information");
  for (auto &block : getGraph()) {
    block.arguments = {};
    for (auto *statement : block.getInstructions())
      for (auto *op : storage.getExpressions(statement)) {
        if (!op->ssa || op->ssa->info != this)
          continue;
        // Unlink all uses before destroying the arena of definitions.
        auto operands = op->ssa->getOperands();
        std::destroy(operands.begin(), operands.end());
        op->ssa = nullptr;
      }
  }
}

void SSAInfo::rename(DominatorTree &tree) {
  auto current = liveIns;
  auto passArguments = [&](CFGBlock *from, CFGBlock *to) {
    for (auto arg : to->getArguments()) {
      auto def = current.lookup(arg.getStorage());
      operands[{from, to}].push_back(def);
      // A fallthrough can leave a block immediately after a write. The
      // write does not use its own result just because the edge does.
      Instruction *owner = nullptr;
      if (from && !from->getInstructions().empty()) {
        auto *last = from->getInstructions().back();
        if (isa<ControlFlowInterface, RegionBranchOpInterface>(last) ||
            last->hasTrait<OpTrait::IsTerminator>())
          owner = last;
      }
      new (edgeUses.Allocate()) SSAOperand(owner, def, from, arg);
    }
  };
  passArguments(nullptr, &getGraph().front());

  // A checkpoint restores just the names changed in the current subtree.
  // This keeps long straight-line functions and deep trees off the C++ stack.
  SmallVector<SSAValue> undo;
  auto define = [&](SSAValue def) {
    undo.push_back(std::exchange(current[def.getStorage()], def));
  };
  SmallVector<std::pair<llvm::DomTreeNodeBase<CFGBlock> *, size_t>> pending;
  pending.emplace_back(tree.getRootNode(), 0);
  while (!pending.empty()) {
    auto [node, checkpoint] = pending.pop_back_val();
    while (undo.size() > checkpoint) {
      auto prev = undo.pop_back_val();
      current[prev.getStorage()] = prev;
    }
    CFGBlock *block = node->getBlock();
    for (auto arg : block->getArguments())
      define(arg);
    for (auto *statement : block->getInstructions()) {
      auto it = accesses.find(statement);
      if (it == accesses.end())
        continue;
      for (SSAAccess &entry : it->second) {
        Value key = entry.access.getStorage();
        if (entry.access.readsStorage()) {
          entry.input = current.lookup(key);
        }
        if (entry.output)
          define(entry.output);
      }
    }
    for (CFGBlock *succ : block->getSuccessors())
      passArguments(block, succ);
    for (auto *child : *node)
      pending.emplace_back(child, undo.size());
  }
}

SSABlockArgument CFGBlock::getArgument(unsigned index) const {
  return arguments[index];
}

ArrayRef<SSAValue> SSAInfo::getSuccessorOperands(CFGBlock *from,
                                                 CFGBlock *to) const {
  auto it = operands.find({from, to});
  if (it == operands.end())
    return {};
  return it->second;
}

ArrayRef<SSAAccess> SSAInfo::getAccesses(Instruction *statement) const {
  auto it = accesses.find(statement);
  if (it == accesses.end())
    return {};
  return it->second;
}

SmallVector<SSAValue> SSAInfo::getReachingDefinitions(SSAValue def) const {
  SmallVector<SSAValue> result, pending = {def};
  llvm::SmallDenseSet<SSAValue, 8> visited;
  while (!pending.empty()) {
    auto next = pending.pop_back_val();
    if (!visited.insert(next).second)
      continue;
    auto arg = dyn_cast<SSABlockArgument>(next);
    if (!arg) {
      result.push_back(next);
      continue;
    }
    auto enqueue = [&](CFGBlock *pred) {
      auto values = getSuccessorOperands(pred, arg.getOwner());
      if (!values.empty())
        pending.push_back(values[arg.getArgNumber()]);
    };
    for (auto *pred : llvm::reverse(arg.getOwner()->getPredecessors()))
      enqueue(pred);
    if (arg.getOwner() == &getGraph().front())
      enqueue(nullptr);
  }
  return result;
}

SSAValue SSAView::getRead(Value key) const {
  if (key && !key.getOwner())
    key = key.getStorage();
  if (getNumOperands() == 1) {
    auto input = getOperand(0);
    return input.getStorage() == key ? input : SSAValue();
  }
  return getInfo().reads.lookup({op, key});
}

Type SSAValue::getType() const {
  if (isMemory())
    return {};
  if (Value source = getStoredValue())
    return source.getType();
  return getStorage().getType();
}

Value SSAValue::getStoredValue() const {
  if (getKind() != Impl::Result)
    return {};
  const auto &access = cast<SSAOpResult>(*this).getAccess().access;
  auto store = dyn_cast<StoreOpInterface>(access.getOwner());
  if (!store || access.getReference() != store.getDestination())
    return {};
  return store.getSource();
}

Instruction *SSAValue::getOwner() const {
  auto *access = llvm::dyn_cast_if_present<const SSAAccess *>(impl->owner);
  return access ? access->access.getOwner() : nullptr;
}

CFGBlock *SSABlockArgument::getOwner() const {
  return llvm::cast<CFGBlock *>(impl->owner);
}

const SSAAccess &SSAOpResult::getAccess() const {
  return *llvm::cast<const SSAAccess *>(impl->owner);
}

SSAOperand::SSAOperand(const SSAAccess &effect)
    : IROperand(effect.access.getOwner(), effect.input), access(&effect) {}

unsigned SSAOperand::getOperandNumber() const {
  if (argument)
    return argument.getArgNumber();
  return this - getOwner()->getSSA().getOpOperands().data();
}

Instruction *SSAView::getStatement() const { return op->ssa->statement; }
const SSAInfo &SSAView::getInfo() const { return *op->ssa->info; }
CFGBlock *SSAView::getBlock() const {
  return getInfo().getGraph().getBlock(getStatement());
}
ArrayRef<SSAAccess> SSAView::getAccesses() const { return op->ssa->accesses; }
ArrayRef<SSAOperand> SSAView::getOpOperands() const {
  return op->ssa->getOperands();
}
ArrayRef<SSAOpResult> SSAView::getResults() const {
  return op->ssa->getResults();
}
