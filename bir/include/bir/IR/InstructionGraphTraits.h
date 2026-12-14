//===- InstructionGraphTraits.h - Expression graph traits -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONGRAPHTRAITS_H
#define BIR_IR_INSTRUCTIONGRAPHTRAITS_H

#include "bir/IR/Instruction.h"
#include "llvm/ADT/GraphTraits.h"

namespace bir::detail {
/// Each operand slot contributes an edge to its expression. Architecture
/// inputs and dropped operands have no instruction to visit.
template <typename NodeT>
struct InstructionGraphTraits {
  using Node = NodeT;
  using NodeRef = Node *;

  struct GetOwner {
    NodeRef operator()(Value value) const {
      return value ? value.getOwner() : nullptr;
    }
  };

  struct HasOwner {
    bool operator()(NodeRef owner) const { return owner != nullptr; }
  };

  using OwnerIterator =
      llvm::mapped_iterator<Instruction::operand_iterator, GetOwner>;
  using ChildIteratorType = llvm::filter_iterator<OwnerIterator, HasOwner>;

  static NodeRef getEntryNode(NodeRef node) { return node; }
  static ChildIteratorType child_begin(NodeRef node) {
    auto operands = const_cast<Instruction *>(node)->getOperands();
    return {{operands.begin(), {}}, {operands.end(), {}}, {}};
  }
  static ChildIteratorType child_end(NodeRef node) {
    OwnerIterator end(const_cast<Instruction *>(node)->operand_end(), {});
    return {end, end, {}};
  }
};
} // namespace bir::detail

namespace llvm {
template <>
struct GraphTraits<bir::Instruction *>
    : bir::detail::InstructionGraphTraits<bir::Instruction> {};

template <>
struct GraphTraits<const bir::Instruction *>
    : bir::detail::InstructionGraphTraits<const bir::Instruction> {};

template <>
struct GraphTraits<Inverse<bir::Instruction *>> {
  using Node = bir::Instruction;
  using NodeRef = Node *;
  using ChildIteratorType = Node::user_iterator;
  static NodeRef getEntryNode(Inverse<NodeRef> inverseGraph) {
    return inverseGraph.Graph;
  }
  static ChildIteratorType child_begin(NodeRef node) {
    return node->user_begin();
  }
  static ChildIteratorType child_end(NodeRef node) { return node->user_end(); }
};

template <>
struct GraphTraits<Inverse<const bir::Instruction *>> {
  using Node = const bir::Instruction;
  using NodeRef = Node *;
  using ChildIteratorType = Node::user_iterator;
  static NodeRef getEntryNode(Inverse<NodeRef> inverseGraph) {
    return inverseGraph.Graph;
  }
  static ChildIteratorType child_begin(NodeRef node) {
    return const_cast<bir::Instruction *>(node)->user_begin();
  }
  static ChildIteratorType child_end(NodeRef node) {
    return const_cast<bir::Instruction *>(node)->user_end();
  }
};
} // namespace llvm

#endif // BIR_IR_INSTRUCTIONGRAPHTRAITS_H
