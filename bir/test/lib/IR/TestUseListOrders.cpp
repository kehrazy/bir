//===- TestUseListOrders.cpp - Check expression use lists -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Block.h"
#include "bir/IR/InstructionGraphTraits.h"
#include "bir/Tools/bir-opt/BirOptMain.h"
#include "llvm/ADT/DepthFirstIterator.h"
#include "llvm/ADT/SetVector.h"
#include <algorithm>

using namespace bir;

/// Model the permutation independently of the intrusive list. Multiple uses
/// by one instruction must stay distinguishable by their operand slots.
static LogicalResult shuffleUses(Value value) {
  SmallVector<OpOperand *> uses;
  for (OpOperand &use : value.getUses())
    uses.push_back(&use);
  if (uses.size() < 2)
    return success();

  // Move the head to the tail. For three or more uses this also distinguishes
  // a permutation from its inverse.
  SmallVector<unsigned> permutation;
  for (unsigned i = 0; i < uses.size(); ++i)
    permutation.push_back(i ? i - 1 : uses.size() - 1);
  value.shuffleUseList(permutation);
  std::rotate(uses.begin(), uses.begin() + 1, uses.end());
  auto current = value.use_begin();
  for (OpOperand *expected : uses) {
    if (current == value.use_end() || &*current != expected ||
        current->getOwner()->getOperand(current->getOperandNumber()) != value)
      return expected->getOwner()->emitOpError("invalid use list permutation");
    ++current;
  }
  if (current != value.use_end())
    return uses.front()->getOwner()->emitOpError("unexpected extra uses");
  return success();
}

static void printUses(Value value) {
  auto &os = llvm::errs();
  if (Instruction *owner = value.getOwner())
    os << owner->getName().getStringRef() << " result #"
       << cast<OpResult>(value).getResultNumber();
  else
    os << "input " << value.getName();
  os << " has " << value.getNumUses()
     << (value.hasOneUse() ? " use\n" : " uses\n");
  for (OpOperand &use : value.getUses())
    os << "  " << use.getOwner()->getName().getStringRef() << " operand #"
       << use.getOperandNumber() << '\n';
}

static llvm::SetVector<Value> collectValues(Block &block) {
  llvm::SetVector<Value> values;
  llvm::df_iterator_default_set<Instruction *> visited;
  for (Instruction &root : block)
    for (Instruction *op : llvm::depth_first_ext(&root, visited)) {
      values.insert(op->getOperands().begin(), op->getOperands().end());
      values.insert(op->getResults().begin(), op->getResults().end());
    }

  return values;
}

namespace test {
void registerUseListTestPasses() {
  registerBirOptPass("test-verify-uselistorder",
                     "Permute use lists and verify operand identity",
                     [](Block &block, const ParserConfig &) {
                       for (Value value : collectValues(block))
                         if (failed(shuffleUses(value)))
                           return failure();
                       return success();
                     });
  registerBirOptPass("test-print-defuse",
                     "Print expression owners and individual operand slots",
                     [](Block &block, const ParserConfig &) {
                       for (Value value : collectValues(block))
                         printUses(value);
                       return success();
                     });
}
} // namespace test
