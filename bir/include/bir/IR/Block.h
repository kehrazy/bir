//===- Block.h - Ordered instruction blocks ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BLOCK_H
#define BIR_IR_BLOCK_H

#include "bir/IR/BlockSupport.h"
#include "llvm/ADT/ilist_node.h"
#include "llvm/ADT/simple_ilist.h"

namespace bir {
class Instruction;
class Region;

/// An ordered list of instructions executed together. Expressions can refer to
/// enclosing values without adding arguments to the block.
class Block : public llvm::ilist_node<Block>,
              public IRObjectWithUseList<BlockOperand> {
public:
  Block() = default;
  Block(const Block &) = delete;
  Block &operator=(const Block &) = delete;
  ~Block();

  Region *getParent() const { return parent; }
  Instruction *getParentOp() const;

  using InstListType = llvm::simple_ilist<Instruction>;
  using iterator = InstListType::iterator;
  iterator begin() { return operations.begin(); }
  iterator end() { return operations.end(); }
  bool empty() const { return operations.empty(); }
  Instruction &front();
  Instruction &back();
  Instruction *getTerminator();
  bool mightHaveTerminator();
  void push_back(Instruction *op) { insert(end(), op); }
  void insert(iterator position, Instruction *op);
  void clear();

  using pred_iterator = PredecessorIterator;
  pred_iterator pred_begin() {
    return pred_iterator((BlockOperand *)getFirstUse());
  }
  pred_iterator pred_end() { return pred_iterator(nullptr); }
  llvm::iterator_range<pred_iterator> getPredecessors() {
    return {pred_begin(), pred_end()};
  }

  /// Return true if this block has no predecessors.
  bool hasNoPredecessors() { return pred_begin() == pred_end(); }

  SuccessorRange getSuccessors() { return SuccessorRange(this); }

private:
  friend class Region;
  friend class Instruction;
  Region *parent = nullptr;
  InstListType operations;
};
} // namespace bir

#endif // BIR_IR_BLOCK_H
