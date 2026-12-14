//===- Value.cpp - Instruction result slots -------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Value.h"
#include "bir/IR/Instruction.h"

using namespace bir;
using namespace bir::detail;

Instruction *OpResultImpl::getOwner() const {
  // Results immediately precede the instruction in reverse order.
  // | Out-of-line N ... 0 | Inline 6 ... 0 | Instruction |
  const InlineOpResult *end;
  if (const auto *result = dyn_cast<InlineOpResult>(this)) {
    end = result + result->getResultNumber() + 1;
  } else {
    const auto *outOfLine = cast<OutOfLineOpResult>(this);
    outOfLine += outOfLine->outOfLineIndex + 1;
    end = reinterpret_cast<const InlineOpResult *>(outOfLine) +
          getMaxInlineResults();
  }
  return reinterpret_cast<Instruction *>(const_cast<InlineOpResult *>(end));
}

OpResultImpl *OpResultImpl::getNextResultAtOffset(intptr_t offset) {
  if (!offset)
    return this;

  // Result addresses decrease as their numbers increase. Only the part
  // beyond the inline array uses the larger out-of-line stride.
  OpResultImpl *result = this;
  if (auto *slot = dyn_cast<InlineOpResult>(this)) {
    intptr_t remaining = getMaxInlineResults() - slot->getResultNumber() - 1;
    if (offset <= remaining)
      return slot - offset;
    result = slot - remaining;
    offset -= remaining;
  }
  return reinterpret_cast<OutOfLineOpResult *>(result) - offset;
}

OpResult::OpResult(Instruction *instruction) {
  assert(instruction && instruction->getNumResults() == 1 &&
         "expected a single result");
  impl = instruction->getResult(0).impl;
}

void OpResult::replaceAllUsesWith(OpResult replacement) const {
  assert(replacement && replacement.getType() == getType() &&
         "expected a replacement of the same type");
  impl->replaceAllUsesWith(replacement);
}

unsigned OpOperand::getOperandNumber() const {
  return this - getOwner()->getOpOperands().data();
}

void OpOperand::set(OpResult value) {
  assert(value && value.getOwner()->getContext() == getOwner()->getContext() &&
         "expected a result from the same context");
  IROperand::set(value);
}

//===----------------------------------------------------------------------===//
// ValueRange
//===----------------------------------------------------------------------===//

ValueRange::ValueRange(ArrayRef<OpResult> values)
    : ValueRange(values.data(), values.size()) {}
ValueRange::ValueRange(OperandRange values)
    : ValueRange(values.begin().getBase(), values.size()) {}
ValueRange::ValueRange(ResultRange values)
    : ValueRange(values.getBase(), values.size()) {}

/// See `llvm::detail::indexed_accessor_range_base` for details.
ValueRange::OwnerT ValueRange::offset_base(const OwnerT &owner,
                                           ptrdiff_t index) {
  if (!index)
    return owner;
  if (const auto *value = llvm::dyn_cast_if_present<const OpResult *>(owner))
    return {value + index};
  if (auto *operand = llvm::dyn_cast_if_present<OpOperand *>(owner))
    return {operand + index};
  return cast<detail::OpResultImpl *>(owner)->getNextResultAtOffset(index);
}
/// See `llvm::detail::indexed_accessor_range_base` for details.
OpResult ValueRange::dereference_iterator(const OwnerT &owner,
                                          ptrdiff_t index) {
  if (const auto *value = llvm::dyn_cast_if_present<const OpResult *>(owner))
    return value[index];
  if (auto *operand = llvm::dyn_cast_if_present<OpOperand *>(owner))
    return operand[index].get();
  return OpResult(
      cast<detail::OpResultImpl *>(owner)->getNextResultAtOffset(index));
}
