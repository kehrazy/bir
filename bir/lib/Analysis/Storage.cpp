//===- Storage.cpp - Collect expression effects ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/Storage.h"
#include "bir/Interfaces/ArchitectureInterfaces.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "bir/Interfaces/SideEffectInterfaces.h"
#include "llvm/ADT/SmallPtrSet.h"

using namespace bir;

void StorageAnalysis::collectEffects(
    Instruction *op, Instruction *statement, Object architecture,
    llvm::SmallVectorImpl<StorageAccess> &accesses) {
  // A region on a CFG statement has its own execution path. A region
  // nested in an operand is opaque until its paths are represented too.
  bool expanded = op == statement && isa<RegionBranchOpInterface>(op);
  auto iface = dyn_cast<MemoryEffectOpInterface>(op);
  if (!iface || (op->getNumRegions() && !expanded)) {
    if (!expanded || !op->hasTrait<OpTrait::HasRecursiveMemoryEffects>())
      accesses.push_back({StorageAccess::Unknown, op, {}, allocator});
    return;
  }
  SmallVector<MemoryEffects::EffectInstance> effects;
  iface.getEffects(effects);
  if (auto state = dyn_cast_if_present<StateEffectsInterface>(architecture))
    state.getStateEffects(op, effects);
  auto isRead = [](auto &effect) {
    return isa<MemoryEffects::Read>(effect.getEffect());
  };
  // Reads of a simultaneous update consume the state before any writes.
  llvm::stable_sort(effects, [&](auto &lhs, auto &rhs) {
    if (lhs.getStage() != rhs.getStage())
      return lhs.getStage() < rhs.getStage();
    return isRead(lhs) && !isRead(rhs);
  });
  for (auto &effect : effects) {
    auto kind = isRead(effect) ? StorageAccess::Read : StorageAccess::Write;
    if (auto *operand = effect.getEffectValue<OpOperand *>();
        operand && operand->getOwner() == op)
      accesses.push_back({kind, operand});
    else
      accesses.push_back({kind, op, effect.getValue(), allocator});
  }
}

StorageAnalysis::StorageAnalysis(ControlFlowGraph &graph,
                                 const DominatorTree &tree,
                                 ArrayRef<Value> liveOuts, Object architecture)
    : graph(graph) {
  if (graph.empty())
    return;
  SmallVector<std::pair<Instruction *, unsigned>> pending;
  llvm::SmallPtrSet<Instruction *, 16> visited;
  SmallVector<const llvm::DomTreeNodeBase<CFGBlock> *> worklist = {
      tree.getRootNode()};
  while (!worklist.empty()) {
    auto *node = worklist.pop_back_val();
    llvm::append_range(worklist, node->children());
    CFGBlock *block = node->getBlock();
    for (Instruction *statement : block->getInstructions()) {
      Evaluation &evaluation = evaluations[statement];
      visited.clear();
      pending.emplace_back(statement, 0);
      while (!pending.empty()) {
        auto &[op, index] = pending.back();
        if (index == 0) {
          if (!visited.insert(op).second) {
            pending.pop_back();
            continue;
          }
          auto [it, inserted] = statements.try_emplace(op, statement);
          if (!inserted) {
            if (it->second &&
                tree.dominates(graph.getBlock(it->second), block)) {
              pending.pop_back();
              continue;
            }
            // Neither evaluation dominates the other. Keep both sets of
            // effects, but do not expose an arbitrary one as the unique site.
            it->second = nullptr;
          }
        }
        if (index < op->getNumOperands()) {
          Value value = op->getOperand(index++);
          if (value && value.getOwner())
            pending.emplace_back(value.getOwner(), 0);
          continue;
        }
        evaluation.expressions.push_back(op);
        collectEffects(op, statement, architecture, evaluation.accesses);
        pending.pop_back();
      }

      if (liveOuts.empty())
        continue;
      auto flow = dyn_cast<ControlFlowInterface>(statement);
      if (flow && flow.getControlFlow().getKind() == ControlFlow::Kind::Return)
        for (Value output : liveOuts) {
          assert(output && !output.getOwner() && "expected named storage");
          evaluation.accesses.push_back(
              {StorageAccess::Read, statement, output, allocator});
        }
    }
  }
}

ArrayRef<StorageAccess>
StorageAnalysis::getAccesses(Instruction *statement) const {
  auto it = evaluations.find(statement);
  if (it == evaluations.end())
    return {};
  return it->second.accesses;
}

ArrayRef<Instruction *>
StorageAnalysis::getExpressions(Instruction *statement) const {
  auto it = evaluations.find(statement);
  if (it == evaluations.end())
    return {};
  return it->second.expressions;
}
