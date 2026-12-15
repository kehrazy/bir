//===- ControlFlowGraph.h - Control flow over BIR statements ----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_CONTROLFLOWGRAPH_H
#define BIR_ANALYSIS_CONTROLFLOWGRAPH_H

#include "bir/IR/Instruction.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/GraphTraits.h"
#include "llvm/ADT/iterator.h"
#include <deque>
#include <optional>

namespace bir {
class ControlFlowGraph;
class SSABlockArgument;

/// A straight-line sequence of borrowed statements. Empty blocks represent
/// control-flow joins, never synthetic instructions in the input program.
class CFGBlock {
public:
  ControlFlowGraph *getParent() const { return parent; }
  unsigned getNumber() const { return number; }
  /// Arguments are present only while an SSA interpretation is attached.
  ArrayRef<SSABlockArgument> getArguments() const { return arguments; }
  unsigned getNumArguments() const { return arguments.size(); }
  SSABlockArgument getArgument(unsigned index) const;
  ArrayRef<Instruction *> getInstructions() const { return instructions; }
  ArrayRef<CFGBlock *> getPredecessors() const { return predecessors; }
  ArrayRef<CFGBlock *> getSuccessors() const { return successors; }
  bool hasUnknownSuccessor() const { return unknownSuccessor; }
  std::optional<uint64_t> getExternalTarget() const { return externalTarget; }
  void printAsOperand(raw_ostream &os, bool printType = false) const;

private:
  friend class ControlFlowGraph;
  friend class SSAInfo;
  ArrayRef<SSABlockArgument> arguments;
  ControlFlowGraph *parent = nullptr;
  unsigned number = 0;
  bool unknownSuccessor = false;
  std::optional<uint64_t> externalTarget;
  SmallVector<Instruction *, 4> instructions;
  SmallVector<CFGBlock *, 2> predecessors, successors;
};

/// Recover intraprocedural control flow from a verified instruction stream.
/// Input order specifies fallthrough. Direct targets resolve within a byte
/// view. Calls have a continuation but do not enter the callee.
///
/// Keep the original instructions alive and unchanged for the lifetime of
/// the graph and any analysis results that depend on it.
class ControlFlowGraph {
public:
  explicit ControlFlowGraph(ArrayRef<Instruction *> instructions);
  ControlFlowGraph(const ControlFlowGraph &) = delete;
  ControlFlowGraph &operator=(const ControlFlowGraph &) = delete;

  using iterator = std::deque<CFGBlock>::iterator;
  iterator begin() { return blocks.begin(); }
  iterator end() { return blocks.end(); }
  CFGBlock &front() { return blocks.front(); }
  bool empty() const { return blocks.empty(); }
  size_t size() const { return blocks.size(); }
  /// With unresolved transfers, dominance and loop membership describe the
  /// conservative graph of possible edges.
  bool hasIndirectControlFlow() const { return indirect; }
  CFGBlock *getBlock(Instruction *statement) const {
    return blockFor.lookup(statement);
  }

private:
  CFGBlock *addBlock();
  static void connect(CFGBlock *from, CFGBlock *to);
  bool indirect = false;
  std::deque<CFGBlock> blocks;
  llvm::DenseMap<Instruction *, CFGBlock *> blockFor;
};
} // namespace bir

namespace llvm {
template <>
struct GraphTraits<bir::CFGBlock *> {
  using NodeRef = bir::CFGBlock *;
  using ChildIteratorType = ArrayRef<NodeRef>::iterator;
  static NodeRef getEntryNode(NodeRef node) { return node; }
  static ChildIteratorType child_begin(NodeRef node) {
    return node->getSuccessors().begin();
  }
  static ChildIteratorType child_end(NodeRef node) {
    return node->getSuccessors().end();
  }
  static unsigned getNumber(const bir::CFGBlock *node) {
    return node->getNumber();
  }
};

template <>
struct GraphTraits<const bir::CFGBlock *> : GraphTraits<bir::CFGBlock *> {
  using NodeRef = const bir::CFGBlock *;
  static NodeRef getEntryNode(NodeRef node) { return node; }
  static ChildIteratorType child_begin(NodeRef node) {
    return node->getSuccessors().begin();
  }
  static ChildIteratorType child_end(NodeRef node) {
    return node->getSuccessors().end();
  }
};

template <>
struct GraphTraits<Inverse<bir::CFGBlock *>> : GraphTraits<bir::CFGBlock *> {
  static NodeRef getEntryNode(Inverse<NodeRef> inverse) {
    return inverse.Graph;
  }
  static ChildIteratorType child_begin(NodeRef node) {
    return node->getPredecessors().begin();
  }
  static ChildIteratorType child_end(NodeRef node) {
    return node->getPredecessors().end();
  }
};

template <>
struct GraphTraits<bir::ControlFlowGraph *> : GraphTraits<bir::CFGBlock *> {
  using GraphType = bir::ControlFlowGraph *;
  using nodes_iterator = pointer_iterator<bir::ControlFlowGraph::iterator>;
  static NodeRef getEntryNode(GraphType graph) { return &graph->front(); }
  static nodes_iterator nodes_begin(GraphType graph) {
    return nodes_iterator(graph->begin());
  }
  static nodes_iterator nodes_end(GraphType graph) {
    return nodes_iterator(graph->end());
  }
  static unsigned getMaxNumber(GraphType graph) { return graph->size(); }
  static unsigned getNumberEpoch(GraphType) { return 0; }
  static size_t size(GraphType graph) { return graph->size(); }
};
} // namespace llvm

#endif // BIR_ANALYSIS_CONTROLFLOWGRAPH_H
