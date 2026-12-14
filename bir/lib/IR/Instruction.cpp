//===- Instruction.cpp - Instruction storage ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Instruction.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/ErrorHandling.h"

using namespace bir;

Instruction *Instruction::create(const InstructionState &state) {
  BIRContext *context = state.name.getContext();
  if (state.operands.size() > UINT32_MAX || state.types.size() > UINT32_MAX)
    llvm::report_fatal_error("too many operands or results");
  assert(llvm::all_of(
             state.types,
             [&](Type type) { return type && type.getContext() == context; }) &&
         "expected result types in this context");
  size_t size = totalSizeToAlloc<Type, uint32_t>(state.types.size(),
                                                 state.operands.size());
  auto *inst = new (context->allocate(size, alignof(Instruction)))
      Instruction(state.name, state.operands.size(), state.types.size());
  llvm::uninitialized_copy(state.types, inst->getTrailingObjects<Type>());
  auto *indices = inst->getTrailingObjects<uint32_t>();
  for (Result operand : state.operands) {
    auto *child = operand.getInstruction();
    assert(child->getContext() == context && "expected a local operand");
    *indices++ = child->firstResult + operand.getResultNumber();
  }
  inst->firstResult = context->registerResults(inst);
  return inst;
}

Result Instruction::getOperandResult(unsigned index) const {
  assert(index < numOperands && "invalid operand number");
  uint32_t slot = getTrailingObjects<uint32_t>()[index];
  auto *owner = getContext()->getResultOwner(slot);
  return owner->getResult(slot - owner->firstResult);
}
