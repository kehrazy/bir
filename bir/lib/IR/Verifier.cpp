//===- Verifier.cpp - Expression verifier ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Verifier.h"
#include "bir/IR/InstructionGraphTraits.h"
#include "llvm/ADT/SCCIterator.h"

using namespace bir;

static LogicalResult verifyInstruction(Instruction &inst) {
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
  for (auto [i, successor] : llvm::enumerate(inst.getSuccessors()))
    if (!successor || !inst.getParentRegion() ||
        successor->getParent() != inst.getParentRegion())
      return inst.emitOpError()
             << "successor #" << i << " must be in the same region";
  if (Region *body = inst.getParentRegion()) {
    if (auto *parent = body->getParentOp())
      if (parent->getContext() != context)
        return inst.emitOpError(
            "belongs to a different context from its parent");
    for (Instruction *user : inst.getUsers()) {
      while (user && user->getParentRegion() != body)
        user = user->getParentOp();
      if (!user)
        return inst.emitOpError("result escapes its region");
    }
  }
  return inst.getName().verifyInvariants(&inst);
}

LogicalResult bir::verify(Instruction *inst, bool verifyRecursively) {
  if (!verifyRecursively)
    return verifyInstruction(*inst);

  for (auto it = llvm::scc_begin(inst); !it.isAtEnd(); ++it) {
    Instruction *current = it->front();
    if (it.hasCycle()) {
      auto error = current->emitOpError("cycle in expression");
      for (Instruction *member : llvm::drop_begin(*it))
        error.attachNote(member->getLoc())
            << "'" << member->getName() << "' is part of the cycle";
      return error;
    }
    if (failed(verifyInstruction(*current)))
      return failure();
  }
  return success();
}
