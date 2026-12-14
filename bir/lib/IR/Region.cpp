//===- Region.cpp - Block and region ownership ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Region.h"
#include "bir/IR/IRMapping.h"
#include "bir/IR/Instruction.h"

using namespace bir;

Block::~Block() { clear(); }

Instruction *Block::getParentOp() const {
  return parent ? parent->getParentOp() : nullptr;
}

Instruction &Block::front() { return operations.front(); }
Instruction &Block::back() { return operations.back(); }

void Block::insert(iterator position, Instruction *op) {
  assert(!op->block && "instruction already belongs to a block");
  assert((!getParentOp() || getParentOp()->getContext() == op->getContext()) &&
         "foreign instruction");
  for (auto *ancestor = getParentOp(); ancestor;
       ancestor = ancestor->getParentOp())
    assert(ancestor != op &&
           "cannot insert an instruction into its own region");
  operations.insert(position, *op);
  op->block = this;
}

void Block::clear() {
  for (Instruction &op : *this)
    op.dropAllReferences();
  while (!empty())
    back().erase();
}

Region::~Region() { dropAllReferences(); }

Block &Region::emplaceBlock() {
  auto *block = new Block();
  block->parent = this;
  blocks.push_back(block);
  return *block;
}

void Region::takeBody(Region &other) {
  assert(this != &other && "cannot take own body");
  dropAllReferences();
  blocks.clear();
  blocks.splice(end(), other.blocks);
  for (Block &block : *this)
    block.parent = this;
}

void Region::cloneInto(Region *dest, IRMapping &mapper) {
  assert(this != dest && "cannot clone into self");
  // Map every result before resolving operands. A rewrite can introduce a
  // reference to an expression later in this block, even from a nested region.
  for (Block &block : *this) {
    Block &copy = dest->emplaceBlock();
    for (Instruction &op : block)
      copy.push_back(op.clone(mapper, Instruction::CloneOptions()));
  }

  SmallVector<Value> operands;
  for (Block &block : *this) {
    for (Instruction &op : block) {
      Instruction *copy = mapper.lookup(&op);
      operands.clear();
      for (Value value : op.getOperands())
        operands.push_back(mapper.lookupOrDefault(value));
      if (!operands.empty())
        copy->setOperands(operands);
      for (auto [source, target] :
           llvm::zip_equal(op.getRegions(), copy->getRegions()))
        source.cloneInto(&target, mapper);
    }
  }
}

void Region::dropAllReferences() {
  for (Block &block : *this)
    for (Instruction &op : block)
      op.dropAllReferences();
}
