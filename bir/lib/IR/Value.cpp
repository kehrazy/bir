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
