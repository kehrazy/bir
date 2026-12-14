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
  size_t size = totalSizeToAlloc<OpResult>(state.operands.size());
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
  llvm::uninitialized_copy(state.operands,
                           inst->getTrailingObjects());
  return inst;
}
