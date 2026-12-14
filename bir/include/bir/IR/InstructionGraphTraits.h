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
#include "llvm/ADT/iterator.h"

namespace bir::detail {
/// Each operand slot contributes an edge to its expression. Architecture
/// inputs and dropped operands have no instruction to visit.
template <typename NodeT>
struct InstructionGraphTraits {
  using Node = NodeT;
  using NodeRef = Node *;

  /// Visit the operand expressions followed by the bodies in region order.
  /// A statement with no results still contributes an edge to its block.
  class ChildIteratorType
      : public llvm::iterator_facade_base<ChildIteratorType,
                                          std::forward_iterator_tag, NodeRef,
                                          ptrdiff_t, NodeRef *, NodeRef> {
  public:
    ChildIteratorType() = default;
    explicit ChildIteratorType(Instruction *op) : op(op) { advance(); }

    NodeRef operator*() const { return current; }
    bool operator==(const ChildIteratorType &other) const {
      return current == other.current &&
             (!current || (op == other.op && operand == other.operand &&
                           region == other.region));
    }
    ChildIteratorType &operator++() {
      advance();
      return *this;
    }
    using ChildIteratorType::iterator_facade_base::operator++;

  private:
    template <typename T, typename List>
    static T *next(T *node, List *list) {
      auto it = std::next(node->getIterator());
      return it == list->end() ? nullptr : &*it;
    }

    void advance() {
      while (operand < op->getNumOperands()) {
        Value value = op->getOperand(operand++);
        if (value && (current = value.getOwner()))
          return;
      }
      if (block) {
        if ((current = next(current, block)))
          return;
        block = next(block, block->getParent());
      }
      while (true) {
        while (block) {
          if (!block->empty()) {
            current = &block->front();
            return;
          }
          block = next(block, block->getParent());
        }
        if (region == op->getNumRegions()) {
          current = nullptr;
          return;
        }
        Region &body = op->getRegion(region++);
        if (!body.empty())
          block = &body.front();
      }
    }

    Instruction *op = nullptr;
    Instruction *current = nullptr;
    Block *block = nullptr;
    unsigned operand = 0, region = 0;
  };

  static NodeRef getEntryNode(NodeRef node) { return node; }
  static ChildIteratorType child_begin(NodeRef node) {
    return ChildIteratorType(const_cast<Instruction *>(node));
  }
  static ChildIteratorType child_end(NodeRef) { return {}; }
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
