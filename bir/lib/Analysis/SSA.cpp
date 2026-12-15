//===- SSA.cpp - Pruned SSA construction ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/SSA.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Support/GenericIteratedDominanceFrontier.h"

using namespace bir;

namespace {
struct Liveness {
  llvm::SmallPtrSet<CFGBlock *, 8> definitions;
  llvm::SmallPtrSet<CFGBlock *, 8> liveIn;
  unsigned version = 0;
};
} // namespace

SSAInfo::SSAInfo(ControlFlowGraph &graph, DominatorTree &tree)
    : storage(graph, tree) {
  if (graph.empty())
    return;

  // Discover the complete set of storage locations first. An opaque
  // operation may affect a location whose first explicit read comes later.
  llvm::MapVector<Value, Liveness> locations;
  for (auto &block : graph)
    for (auto *statement : block.getInstructions())
      for (const StorageAccess &access : storage.getAccesses(statement))
        locations[access.getStorage()];

  for (auto &block : graph) {
    for (auto *statement : block.getInstructions()) {
      auto record = [&](StorageAccess access) {
        Value key = access.getStorage();
        Liveness &state = locations[key];
        if ((access.kind != StorageAccess::Write || !key) &&
            !state.definitions.contains(&block))
          state.liveIn.insert(&block);
        if (access.kind != StorageAccess::Read)
          state.definitions.insert(&block);
        accesses[statement].push_back({access});
      };
      for (const StorageAccess &access : storage.getAccesses(statement)) {
        if (access.kind != StorageAccess::Unknown) {
          record(access);
          continue;
        }
        for (auto &entry : locations)
          record({StorageAccess::Unknown, access.operation, entry.first});
      }
    }
  }

  llvm::DenseMap<CFGBlock *, SmallVector<Value, 2>> required;
  for (auto &[key, state] : locations) {
    definitions.push_back({SSADefinition::LiveIn, key, 0});
    liveIns[key] = &definitions.back();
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
    for (Value key : required.lookup(&block)) {
      auto &args = arguments[&block];
      definitions.push_back({SSADefinition::BlockArgument, key,
                             ++locations[key].version, &block, nullptr,
                             static_cast<unsigned>(args.size())});
      args.push_back(&definitions.back());
    }
    for (auto *statement : block.getInstructions()) {
      auto it = accesses.find(statement);
      if (it == accesses.end())
        continue;
      for (auto &entry : it->second) {
        auto access = entry.access;
        if (access.kind == StorageAccess::Read)
          continue;
        Value key = access.getStorage();
        auto kind = access.kind == StorageAccess::Write
                        ? SSADefinition::Write
                        : SSADefinition::Clobber;
        definitions.push_back(
            {kind, key, ++locations[key].version, &block, access.operation});
        entry.output = &definitions.back();
      }
    }
  }

  rename(tree);
  for (auto &block : graph)
    for (Instruction *statement : block.getInstructions())
      for (Instruction *op : storage.getExpressions(statement))
        if (storage.getStatement(op)) {
          assert(!op->ssa && "instruction already has an SSA view");
          op->ssa = this;
        }
}

SSAInfo::~SSAInfo() {
  for (auto &block : getGraph())
    for (Instruction *statement : block.getInstructions())
      for (Instruction *op : storage.getExpressions(statement))
        if (op->ssa == this)
          op->ssa = nullptr;
}

void SSAInfo::rename(DominatorTree &tree) {
  auto current = liveIns;
  auto passArguments = [&](CFGBlock *from, CFGBlock *to) {
    for (auto *arg : getArguments(to)) {
      auto *def = current.lookup(arg->storage);
      operands[{from, to}].push_back(def);
      uses[def].push_back({nullptr, from, arg});
    }
  };
  passArguments(nullptr, &getGraph().front());

  // A checkpoint restores just the names changed in the current subtree.
  // This keeps long straight-line functions and deep trees off the C++ stack.
  SmallVector<const SSADefinition *> undo;
  auto define = [&](const SSADefinition *def) {
    undo.push_back(std::exchange(current[def->storage], def));
  };
  SmallVector<std::pair<llvm::DomTreeNodeBase<CFGBlock> *, size_t>> pending;
  pending.emplace_back(tree.getRootNode(), 0);
  while (!pending.empty()) {
    auto [node, checkpoint] = pending.pop_back_val();
    while (undo.size() > checkpoint) {
      auto *prev = undo.pop_back_val();
      current[prev->storage] = prev;
    }
    CFGBlock *block = node->getBlock();
    for (auto *arg : getArguments(block))
      define(arg);
    for (auto *statement : block->getInstructions()) {
      auto it = accesses.find(statement);
      if (it == accesses.end())
        continue;
      for (SSAAccess &entry : it->second) {
        Value key = entry.access.getStorage();
        if (entry.access.kind != StorageAccess::Write || !key) {
          entry.input = current.lookup(key);
          uses[entry.input].push_back(
              {entry.access.operation, nullptr, nullptr});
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

ArrayRef<const SSADefinition *> SSAInfo::getArguments(CFGBlock *block) const {
  auto it = arguments.find(block);
  if (it == arguments.end())
    return {};
  return it->second;
}

ArrayRef<const SSADefinition *>
SSAInfo::getSuccessorOperands(CFGBlock *from, CFGBlock *to) const {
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

ArrayRef<SSAUse> SSAInfo::getUses(const SSADefinition *def) const {
  auto it = uses.find(def);
  if (it == uses.end())
    return {};
  return it->second;
}

SmallVector<const SSADefinition *>
SSAInfo::getReachingDefinitions(const SSADefinition *def) const {
  SmallVector<const SSADefinition *> result, pending = {def};
  llvm::SmallPtrSet<const SSADefinition *, 8> visited;
  while (!pending.empty()) {
    auto *next = pending.pop_back_val();
    if (!visited.insert(next).second)
      continue;
    if (next->kind != SSADefinition::BlockArgument) {
      result.push_back(next);
      continue;
    }
    auto enqueue = [&](CFGBlock *pred) {
      auto values = getSuccessorOperands(pred, next->block);
      if (!values.empty())
        pending.push_back(values[next->argumentNumber]);
    };
    for (auto *pred : llvm::reverse(next->block->getPredecessors()))
      enqueue(pred);
    if (next->block == &getGraph().front())
      enqueue(nullptr);
  }
  return result;
}

const SSADefinition *SSAView::getRead(Value key) const {
  for (auto &entry : getAccesses())
    if (entry.access.operation == op && entry.input &&
        entry.input->storage == key)
      return entry.input;
  return nullptr;
}
