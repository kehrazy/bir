//===- ControlFlowGraph.cpp - Recover basic blocks and edges --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/ControlFlowGraph.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "bir/Interfaces/SideEffectInterfaces.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Support/raw_ostream.h"

using namespace bir;

void CFGBlock::printAsOperand(raw_ostream &os, bool) const {
  os << "^bb" << number;
}

CFGBlock *ControlFlowGraph::addBlock() {
  auto &block = blocks.emplace_back();
  block.parent = this;
  block.number = blocks.size() - 1;
  return &block;
}

void ControlFlowGraph::connect(CFGBlock *from, CFGBlock *to) {
  if (from->successors.empty() || from->successors.back() != to) {
    from->successors.push_back(to);
    to->predecessors.push_back(from);
  }
}

ControlFlowGraph::ControlFlowGraph(ArrayRef<Instruction *> instructions) {
  using Kind = ControlFlow::Kind;
  using Address = std::pair<Attribute, uint64_t>;
  llvm::DenseMap<Address, Instruction *> addresses;
  for (Instruction *op : instructions) {
    if (auto loc = dyn_cast<ByteRangeLoc>(op->getLoc())) {
      auto [it, inserted] =
          addresses.try_emplace({loc.getView(), loc.getOffset()}, op);
      if (!inserted)
        it->second = nullptr;
    }
  }

  // Resolve targets before splitting, including backward branches and
  // transfers nested in structured control flow.
  llvm::SmallPtrSet<Instruction *, 16> leaders;
  llvm::DenseMap<Instruction *, ControlFlow> transfers;
  llvm::DenseMap<Instruction *, Instruction *> targets;
  SmallVector<Instruction *> worklist(instructions);
  while (!worklist.empty()) {
    Instruction *op = worklist.pop_back_val();
    if (isa<RegionBranchOpInterface>(op)) {
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (Instruction &nested : block)
            if (nested.use_empty())
              worklist.push_back(&nested);
      continue;
    }
    auto iface = dyn_cast<ControlFlowInterface>(op);
    if (!iface && isa<MemoryEffectOpInterface>(op) && !op->getNumRegions())
      continue;
    auto flow = iface ? iface.getControlFlow() : ControlFlow::getStructured();
    if (flow.getKind() == Kind::FallThrough)
      continue;
    transfers.try_emplace(op, flow);
    if (flow.getKind() != Kind::Jump &&
        flow.getKind() != Kind::ConditionalJump) {
      indirect |= flow.getKind() == Kind::Structured;
      continue;
    }
    auto loc = dyn_cast<ByteRangeLoc>(op->getLoc());
    if (!loc || !flow.getTarget()) {
      indirect = true;
      continue;
    }
    auto it = addresses.find({loc.getView(), *flow.getTarget()});
    if (it == addresses.end())
      continue;
    if (!it->second) {
      indirect = true;
      continue;
    }
    targets[op] = it->second;
    leaders.insert(it->second);
  }

  if (indirect)
    leaders.insert(instructions.begin(), instructions.end());

  SmallVector<CFGBlock *> jumps;
  auto append = [&](auto &self, CFGBlock *block,
                    Instruction *op) -> CFGBlock * {
    if (!block)
      block = addBlock();
    else if (!block->instructions.empty() && leaders.contains(op)) {
      auto *next = addBlock();
      connect(block, next);
      block = next;
    }
    block->instructions.push_back(op);
    blockFor[op] = block;
    if (auto branch = dyn_cast<RegionBranchOpInterface>(op)) {
      llvm::DenseMap<Region *, CFGBlock *> entries;
      for (Region &region : op->getRegions())
        if (!region.empty())
          entries[&region] = addBlock();
      CFGBlock *join = addBlock();
      entries[nullptr] = join;
      auto link = [&](CFGBlock *exit, Region *from) {
        SmallVector<Region *> successors;
        branch.getSuccessorRegions(from, successors);
        for (Region *to : successors)
          connect(exit, entries.lookup(to));
      };
      link(block, nullptr);
      for (Region &region : op->getRegions()) {
        if (region.empty())
          continue;
        CFGBlock *exit = entries.lookup(&region);
        for (Instruction &nested : region.front()) {
          if (!nested.use_empty())
            continue;
          exit = self(self, exit, &nested);
          if (!exit)
            break;
        }
        if (exit)
          link(exit, &region);
      }
      return join->predecessors.empty() ? nullptr : join;
    }

    auto it = transfers.find(op);
    if (it == transfers.end())
      return block;
    auto flow = it->second;
    if (flow.getKind() == Kind::Return || flow.getKind() == Kind::Trap)
      return nullptr;
    if (flow.getKind() != Kind::Call)
      jumps.push_back(block);
    if (flow.getKind() == Kind::Jump)
      return nullptr;
    CFGBlock *next = addBlock();
    connect(block, next);
    return next;
  };

  CFGBlock *current = nullptr;
  for (Instruction *op : instructions)
    current = append(append, current, op);

  // Indirect transfers may enter at any instruction in the same view. Share
  // the fan-out so multiple indirect branches do not make a quadratic CFG.
  llvm::DenseMap<Attribute, CFGBlock *> dispatch;
  CFGBlock *unscoped = nullptr;
  for (CFGBlock *block : jumps) {
    Instruction *op = block->instructions.back();
    if (auto *target = targets.lookup(op)) {
      connect(block, getBlock(target));
      continue;
    }
    auto loc = dyn_cast<ByteRangeLoc>(op->getLoc());
    auto address = transfers.find(op)->second.getTarget();
    if (address && loc && !addresses.count({loc.getView(), *address})) {
      block->externalTarget = address;
      continue;
    }
    block->unknownSuccessor = true;
    Attribute view = loc ? loc.getView() : Attribute();
    CFGBlock *&entry = loc ? dispatch[view] : unscoped;
    if (!entry) {
      entry = addBlock();
      for (Instruction *target : instructions) {
        auto dest = dyn_cast<ByteRangeLoc>(target->getLoc());
        if (!loc || !dest || dest.getView() == view)
          connect(entry, getBlock(target));
      }
    }
    connect(block, entry);
  }
}
