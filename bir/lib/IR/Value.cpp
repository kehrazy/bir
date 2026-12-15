//===- Value.cpp - Values and results -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Value.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Instruction.h"

using namespace bir;
using namespace bir::detail;

namespace bir::detail {
struct ArgumentImpl final : ValueImpl {
  ArgumentImpl(Type type, StringAttr name, Value storage = {})
      : ValueImpl(type, Kind::Argument), name(name), storage(storage) {}

  ~ArgumentImpl() { dropAllUses(); }

  StringAttr name;
  Value storage;
};
} // namespace bir::detail

Value Value::createInput(StringRef name, Type type) {
  BIRContext *context = type.getContext();
  return context->create<ArgumentImpl>(type, StringAttr::get(context, name));
}

Value Value::createInputView(Value input, Type type) {
  assert(!input.getOwner() && type.getContext() == input.getContext());
  auto *arg = static_cast<ArgumentImpl *>(input.impl);
  return type.getContext()->create<ArgumentImpl>(type, arg->name,
                                                 input.getStorage());
}

Value Value::getStorage() const {
  if (getOwner())
    return {};
  Value storage = static_cast<ArgumentImpl *>(impl)->storage;
  return storage ? storage : *this;
}

StringRef Value::getName() const {
  if (impl->getKind() == detail::ValueImpl::Kind::Argument)
    return static_cast<detail::ArgumentImpl *>(impl)->name.getValue();
  return {};
}

Instruction *OpResultImpl::getOwner() const {
  // Results immediately precede the instruction in reverse order.
  // | Out-of-line N ... 0 | Inline 5 ... 0 | Instruction |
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

Value::Value(Instruction *instruction) {
  assert(instruction && instruction->getNumResults() == 1 &&
         "expected a single result");
  impl = instruction->getResult(0).impl;
}

Instruction *Value::getOwner() const {
  if (auto result = llvm::dyn_cast<OpResult>(*this))
    return result.getOwner();
  return nullptr;
}

unsigned Value::getNumUses() const {
  return (unsigned)std::distance(use_begin(), use_end());
}

bool Value::hasNUses(unsigned n) const {
  return llvm::hasNItems(use_begin(), use_end(), n);
}

bool Value::hasNUsesOrMore(unsigned n) const {
  return llvm::hasNItemsOrMore(use_begin(), use_end(), n);
}

//===----------------------------------------------------------------------===//
// Value::UseLists
//===----------------------------------------------------------------------===//

void Value::replaceAllUsesExcept(
    Value newValue, const llvm::SmallPtrSetImpl<Instruction *> &exceptions) {
  for (OpOperand &use : llvm::make_early_inc_range(getUses())) {
    if (exceptions.count(use.getOwner()) == 0)
      use.set(newValue);
  }
}

void Value::replaceAllUsesExcept(Value newValue, Instruction *exceptedUser) {
  for (OpOperand &use : llvm::make_early_inc_range(getUses())) {
    if (use.getOwner() != exceptedUser)
      use.set(newValue);
  }
}

bool Value::replaceUsesWithIf(
    Value newValue, llvm::function_ref<bool(OpOperand &)> shouldReplace) {
  bool replaced = false;
  for (OpOperand &use : llvm::make_early_inc_range(getUses())) {
    if (shouldReplace(use)) {
      use.set(newValue);
      replaced = true;
    }
  }
  return replaced;
}

/// Shuffles the use-list order according to the provided indices.
void Value::shuffleUseList(ArrayRef<unsigned> indices) {
  getImpl()->shuffleUseList(indices);
}

unsigned OpOperand::getOperandNumber() const {
  return this - getOwner()->getOpOperands().data();
}

//===----------------------------------------------------------------------===//
// ValueRange
//===----------------------------------------------------------------------===//

ValueRange::ValueRange(ArrayRef<Value> values)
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
  if (const auto *value = llvm::dyn_cast_if_present<const Value *>(owner))
    return {value + index};
  if (auto *operand = llvm::dyn_cast_if_present<OpOperand *>(owner))
    return {operand + index};
  return cast<detail::OpResultImpl *>(owner)->getNextResultAtOffset(index);
}
/// See `llvm::detail::indexed_accessor_range_base` for details.
Value ValueRange::dereference_iterator(const OwnerT &owner, ptrdiff_t index) {
  if (const auto *value = llvm::dyn_cast_if_present<const Value *>(owner))
    return value[index];
  if (auto *operand = llvm::dyn_cast_if_present<OpOperand *>(owner))
    return operand[index].get();
  return Value(
      cast<detail::OpResultImpl *>(owner)->getNextResultAtOffset(index));
}
