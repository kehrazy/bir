//===- Block.h - Ordered instruction blocks ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BLOCK_H
#define BIR_IR_BLOCK_H

#include "llvm/ADT/ilist_node.h"
#include "llvm/ADT/simple_ilist.h"

namespace bir {
class Instruction;
class Region;

/// An ordered list of instructions executed together. Expressions can refer to
/// enclosing values without adding arguments to the block.
class Block : public llvm::ilist_node<Block> {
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
  void push_back(Instruction *op) { insert(end(), op); }
  void insert(iterator position, Instruction *op);
  void clear();

private:
  friend class Region;
  friend class Instruction;
  Region *parent = nullptr;
  InstListType operations;
};
} // namespace bir

#endif // BIR_IR_BLOCK_H
