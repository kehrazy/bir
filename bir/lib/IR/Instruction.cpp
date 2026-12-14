//===- Instruction.cpp - Instruction storage ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Instruction.h"
#include "bir/IR/OpDefinition.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/ErrorHandling.h"

using namespace bir;

Instruction *Instruction::create(const InstructionState &state) {
  BIRContext *context = state.name.getContext();
  if (state.operands.size() > INT32_MAX || state.types.size() > UINT32_MAX)
    llvm::report_fatal_error("too many operands or results");
  assert(llvm::all_of(
             state.types,
             [&](Type type) { return type && type.getContext() == context; }) &&
         "expected result types in this context");
  unsigned numInline = OpResult::getNumInline(state.types.size());
  unsigned numTrailing = OpResult::getNumTrailing(state.types.size());
  size_t prefix = prefixAllocSize(numTrailing, numInline);
  bool needsOperands =
      !state.operands.empty() || !state.name.hasTrait<OpTrait::ZeroOperands>();
  size_t size = totalSizeToAlloc<detail::OperandStorage, OpOperand>(
      needsOperands, state.operands.size());
  auto *storage = static_cast<char *>(
      context->allocate(prefix + size, alignof(Instruction)));
  auto *inst = new (storage + prefix)
      Instruction(state.name, needsOperands, state.types.size());

  auto type = state.types.begin();
  for (unsigned i = 0; i < numInline; ++i, ++type)
    new (inst->getInlineOpResult(i)) detail::InlineOpResult(*type, i);
  for (unsigned i = 0; i < numTrailing; ++i, ++type)
    new (inst->getOutOfLineOpResult(i)) detail::OutOfLineOpResult(*type, i);

  assert(llvm::all_of(state.operands,
                      [&](Value operand) {
                        return operand &&
                               operand.getDefiningOp()->getContext() == context;
                      }) &&
         "expected operands in this context");
  if (needsOperands)
    new (inst->getTrailingObjects<detail::OperandStorage>())
        detail::OperandStorage(inst, inst->getTrailingObjects<OpOperand>(),
                               state.operands);
  context->addDestructor(
      inst, [](void *ptr) { static_cast<Instruction *>(ptr)->~Instruction(); });
  return inst;
}

void Instruction::erase() { destroy(); }

Instruction::~Instruction() {
  if (erased)
    return;
  // A rewrite can make an older instruction refer to a younger one.
  for (OpResult result : getResults())
    result.dropAllUses();
  destroy();
}

void Instruction::destroy() {
  assert(!erased && use_empty() && "expected a live instruction with no users");
  if (hasOperandStorage)
    getOperandStorage().~OperandStorage();
  for (OpResult result : getResults()) {
    if (auto *slot = dyn_cast<detail::InlineOpResult>(result.getImpl()))
      slot->~InlineOpResult();
    else
      cast<detail::OutOfLineOpResult>(result.getImpl())->~OutOfLineOpResult();
  }
  hasOperandStorage = false;
  numResults = 0;
  erased = true;
}

void Instruction::setOperands(ValueRange operands) {
  if (LLVM_LIKELY(hasOperandStorage))
    return getOperandStorage().setOperands(this, operands);
  assert(operands.empty() && "setting operands without an operand storage");
}

void Instruction::setOperands(unsigned start, unsigned length,
                              ValueRange operands) {
  assert(start <= getNumOperands() && length <= getNumOperands() - start &&
         "invalid operand range specified");
  if (LLVM_LIKELY(hasOperandStorage))
    return getOperandStorage().setOperands(this, start, length, operands);
  assert(operands.empty() && "setting operands without an operand storage");
}

void Instruction::eraseOperands(const llvm::BitVector &eraseIndices) {
  assert(eraseIndices.size() == getNumOperands());
  if (hasOperandStorage)
    getOperandStorage().eraseOperands(eraseIndices);
}

void Instruction::dropAllReferences() {
  for (OpOperand &operand : getOpOperands())
    operand.drop();
}
