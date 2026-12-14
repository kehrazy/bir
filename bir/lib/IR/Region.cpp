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
#include "bir/IR/OpDefinition.h"

using namespace bir;

/// Provide the use list that is attached to the given block.
IRObjectWithUseList<BlockOperand> *BlockOperand::getUseList(Block *value) {
  return value;
}

/// Return which operand this is in the operand list.
unsigned BlockOperand::getOperandNumber() const {
  return this - &getOwner()->getBlockOperands()[0];
}

Block *PredecessorIterator::unwrap(BlockOperand &value) {
  return value.getOwner()->getBlock();
}

/// Get the successor number in the predecessor terminator.
unsigned PredecessorIterator::getSuccessorIndex() const {
  return I->getOperandNumber();
}

//===----------------------------------------------------------------------===//
// Successors
//===----------------------------------------------------------------------===//

SuccessorRange::SuccessorRange() : SuccessorRange(nullptr, 0) {}

SuccessorRange::SuccessorRange(Block *block) : SuccessorRange() {
  if (block->empty())
    return;
  Instruction *term = &block->back();
  if ((count = term->getNumSuccessors()))
    base = term->getBlockOperands().data();
}

SuccessorRange::SuccessorRange(Instruction *term) : SuccessorRange() {
  if ((count = term->getNumSuccessors()))
    base = term->getBlockOperands().data();
}

BlockRange::BlockRange(ArrayRef<Block *> blocks) : BlockRange(nullptr, 0) {
  if ((count = blocks.size()))
    base = blocks.data();
}

BlockRange::BlockRange(SuccessorRange successors)
    : BlockRange(successors.begin().getBase(), successors.size()) {}

/// See `llvm::detail::indexed_accessor_range_base` for details.
BlockRange::OwnerT BlockRange::offset_base(OwnerT object, ptrdiff_t index) {
  if (auto *operand = llvm::dyn_cast_if_present<BlockOperand *>(object))
    return {operand + index};
  return {llvm::dyn_cast_if_present<Block *const *>(object) + index};
}

/// See `llvm::detail::indexed_accessor_range_base` for details.
Block *BlockRange::dereference_iterator(OwnerT object, ptrdiff_t index) {
  if (const auto *operand = llvm::dyn_cast_if_present<BlockOperand *>(object))
    return operand[index].get();
  return llvm::dyn_cast_if_present<Block *const *>(object)[index];
}

Block::~Block() { clear(); }

Instruction *Block::getParentOp() const {
  return parent ? parent->getParentOp() : nullptr;
}

Instruction &Block::front() { return operations.front(); }
Instruction &Block::back() { return operations.back(); }

/// Get the terminator operation of this block. This function asserts that
/// the block might have a valid terminator operation.
Instruction *Block::getTerminator() {
  assert(mightHaveTerminator());
  return &back();
}

/// Check whether this block might have a terminator.
bool Block::mightHaveTerminator() {
  return !empty() && back().getName().mightHaveTrait<OpTrait::IsTerminator>();
}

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
  push_back(block);
  return *block;
}

void Region::push_back(Block *block) {
  assert(!block->getParent() && "block already has a parent");
  block->parent = this;
  blocks.push_back(block);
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
    mapper.map(&block, &dest->emplaceBlock());
  }
  for (Block &block : *this) {
    Block &copy = *mapper.lookup(&block);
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
