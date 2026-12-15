//===- TestDataFlow.cpp - Check SSA by backwards search -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/SSA.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/DepthFirstIterator.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Support/CommandLine.h"

using namespace bir;

namespace {
llvm::cl::opt<bool> testDataFlow(
    "test-data-flow", llvm::cl::Hidden,
    llvm::cl::desc("Cross-check SSA against a backwards CFG search"));

using AccessList = SmallVector<const SSAAccess *, 8>;
using BlockAccesses = llvm::DenseMap<CFGBlock *, AccessList>;

/// Search backwards to the first write on each incoming path. The initial
/// block has two different search positions in a loop: just before the read
/// on this iteration, and after the last write on an earlier iteration.
/// No dominance, SSA block arguments or operand links guide this search.
bool checkRead(const SSAInfo &ssa, const BlockAccesses &blocks, CFGBlock *block,
               ArrayRef<const SSAAccess *> before, Value key, SSAValue input) {
  if (!input || input.getStorage() != key)
    return false;
  llvm::SmallDenseSet<SSAValue, 4> expected;
  SmallVector<CFGBlock *> pending;
  auto visit = [&](CFGBlock *current, ArrayRef<const SSAAccess *> accesses) {
    for (auto *effect : llvm::reverse(accesses)) {
      if (effect->access.getStorage() == key &&
          effect->access.getKind() != StorageAccess::Read) {
        expected.insert(effect->output);
        return;
      }
    }
    if (current == &ssa.getGraph().front())
      expected.insert(ssa.getLiveIn(key));
    llvm::append_range(pending, current->getPredecessors());
  };
  visit(block, before);
  llvm::SmallPtrSet<CFGBlock *, 8> visited;
  while (!pending.empty()) {
    CFGBlock *pred = pending.pop_back_val();
    if (!visited.insert(pred).second)
      continue;
    auto it = blocks.find(pred);
    if (it != blocks.end())
      visit(pred, it->second);
  }

  for (auto actual : ssa.getReachingDefinitions(input))
    if (!expected.erase(actual))
      return false;
  return expected.empty();
}
} // namespace

namespace test {
LogicalResult checkDataFlow(const SSAInfo &ssa) {
  if (!testDataFlow || ssa.getGraph().empty())
    return success();

  // Include reachable empty blocks. A predecessor outside this set
  // contributes no values even when it branches to a reachable join.
  BlockAccesses blocks;
  for (auto *block : llvm::depth_first(&ssa.getGraph().front())) {
    auto &effects = blocks[block];
    for (auto *statement : block->getInstructions())
      for (const SSAAccess &access : ssa.getAccesses(statement))
        effects.push_back(&access);
  }

  for (auto *block : llvm::depth_first(&ssa.getGraph().front())) {
    ArrayRef<const SSAAccess *> accesses = blocks.find(block)->second;
    for (auto [i, access] : llvm::enumerate(accesses)) {
      auto *op = access->access.getOwner();
      Value key = access->access.getStorage();
      bool writes = access->access.getKind() != StorageAccess::Read;
      bool reads = access->access.getKind() != StorageAccess::Write || !key;
      if (bool(access->output) != writes ||
          (writes && (access->output.getOwner() != op ||
                      access->output.getStorage() != key)))
        return op->emitOpError("missing or misplaced SSA result");
      if (bool(access->input) != reads ||
          (reads && !checkRead(ssa, blocks, block, accesses.take_front(i), key,
                               access->input)))
        return op->emitOpError("wrong reaching definitions for ")
               << (key ? key.getName() : StringRef("memory"));
    }
  }
  return success();
}
} // namespace test
