//===- Region.h - Regions of an instruction ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_REGION_H
#define BIR_IR_REGION_H

#include "bir/IR/Block.h"
#include "llvm/ADT/ilist.h"

namespace bir {
class IRMapping;

/// A region owns its blocks. Its parent instruction defines when they run.
class Region {
public:
  explicit Region(Instruction *parent = nullptr) : parent(parent) {}
  Region(const Region &) = delete;
  Region &operator=(const Region &) = delete;
  ~Region();

  Instruction *getParentOp() const { return parent; }
  using BlockListType = llvm::iplist<Block>;
  using iterator = BlockListType::iterator;
  iterator begin() { return blocks.begin(); }
  iterator end() { return blocks.end(); }
  bool empty() const { return blocks.empty(); }
  bool hasOneBlock() { return llvm::hasSingleElement(*this); }
  Block &front() { return blocks.front(); }
  Block &back() { return blocks.back(); }
  Block &emplaceBlock();
  void push_back(Block *block);
  void takeBody(Region &other);
  void cloneInto(Region *dest, IRMapping &mapper);
  void dropAllReferences();

private:
  Instruction *parent;
  BlockListType blocks;
};
} // namespace bir

#endif // BIR_IR_REGION_H
