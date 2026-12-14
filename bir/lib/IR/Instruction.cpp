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
  unsigned numInline = OpResult::getNumInline(state.types.size());
  unsigned numTrailing = OpResult::getNumTrailing(state.types.size());
  size_t prefix = prefixAllocSize(numTrailing, numInline);
  size_t size = totalSizeToAlloc<OpOperand>(state.operands.size());
  auto *storage = static_cast<char *>(
      context->allocate(prefix + size, alignof(Instruction)));
  auto *inst = new (storage + prefix)
      Instruction(state.name, state.operands.size(), state.types.size());

  auto type = state.types.begin();
  for (unsigned i = 0; i < numInline; ++i, ++type)
    new (inst->getInlineOpResult(i)) detail::InlineOpResult(*type, i);
  for (unsigned i = 0; i < numTrailing; ++i, ++type)
    new (inst->getOutOfLineOpResult(i)) detail::OutOfLineOpResult(*type, i);

  assert(llvm::all_of(state.operands,
                      [&](OpResult operand) {
                        return operand &&
                               operand.getOwner()->getContext() == context;
                      }) &&
         "expected operands in this context");
  for (auto [index, operand] : llvm::enumerate(state.operands))
    new (&inst->getTrailingObjects()[index]) OpOperand(inst, operand);
  context->addDestructor(
      inst, [](void *ptr) { static_cast<Instruction *>(ptr)->~Instruction(); });
  return inst;
}

Instruction::~Instruction() {
  // A rewrite can make an older instruction refer to a younger one. Unlink
  // any such uses before reclaiming this instruction's result storage.
  for (OpOperand &operand : getOpOperands())
    operand.~OpOperand();
  for (OpResult result : getResults()) {
    result.impl->dropAllUses();
    if (auto *slot = dyn_cast<detail::InlineOpResult>(result.impl))
      slot->~InlineOpResult();
    else
      cast<detail::OutOfLineOpResult>(result.impl)->~OutOfLineOpResult();
  }
}

void Instruction::dropAllReferences() {
  for (OpOperand &operand : getOpOperands())
    operand.drop();
}
