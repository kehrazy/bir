//===- Verifier.cpp - Expression verifier ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Verifier.h"
#include "bir/IR/Instruction.h"
#include "llvm/ADT/PointerIntPair.h"
#include "llvm/ADT/SmallPtrSet.h"

using namespace bir;

static LogicalResult verifyOnEntrance(Instruction &inst) {
  BIRContext *context = inst.getContext();
  for (auto [i, result] : llvm::enumerate(inst.getResults()))
    if (!result.getType() || result.getType().getContext() != context)
      return inst.emitOpError()
             << "requires a result type in this context at index " << i;
  for (auto [i, operand] : llvm::enumerate(inst.getOperands())) {
    if (!operand)
      return inst.emitOpError() << "operand #" << i << " is null";
    if (!operand.getType() || operand.getType().getContext() != context)
      return inst.emitOpError()
             << "requires an operand type in this context at index " << i;
  }
  return inst.getName().verifyInvariants(&inst);
}

LogicalResult bir::verify(Instruction *inst, bool verifyRecursively) {
  if (!verifyRecursively)
    return verifyOnEntrance(*inst);

  // The same subtree may occur under several parents. A second visit while
  // it is still on the active path is a cycle.
  llvm::SmallPtrSet<Instruction *, 16> active, verified;
  using WorkItemEntry = llvm::PointerIntPair<Instruction *, 1, bool>;
  SmallVector<WorkItemEntry> worklist{{inst, false}};
  while (!worklist.empty()) {
    WorkItemEntry &top = worklist.back();
    Instruction *current = top.getPointer();
    if (top.getInt()) {
      active.erase(current);
      verified.insert(current);
      worklist.pop_back();
      continue;
    }
    if (verified.contains(current)) {
      worklist.pop_back();
      continue;
    }
    if (!active.insert(current).second)
      return current->emitOpError("cycle in expression");
    if (failed(verifyOnEntrance(*current)))
      return failure();
    top.setInt(true);
    for (Value operand : llvm::reverse(current->getOperands()))
      if (Instruction *owner = operand.getOwner())
        worklist.emplace_back(owner, false);
  }
  return success();
}
