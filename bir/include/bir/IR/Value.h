//===- Value.h - Instruction result slots -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_VALUE_H
#define BIR_IR_VALUE_H

#include "bir/IR/Types.h"
#include "bir/IR/UseDefLists.h"
#include "llvm/ADT/PointerIntPair.h"

namespace bir {
class Instruction;
class OpOperand;

namespace detail {
class OperandStorage;

/// The low bits of the type encode the first seven result numbers. The
/// remaining tag denotes a slot whose index follows the common header.
class alignas(8) OpResultImpl : public IRObjectWithUseList<OpOperand> {
public:
  Type getType() const { return typeAndKind.getPointer(); }
  unsigned getKind() const { return typeAndKind.getInt(); }
  Instruction *getOwner() const;
  unsigned getResultNumber() const;
  OpResultImpl *getNextResultAtOffset(intptr_t offset);
  static constexpr unsigned getMaxInlineResults() { return 7; }

protected:
  OpResultImpl(Type type, unsigned kind) : typeAndKind(type, kind) {}

private:
  llvm::PointerIntPair<Type, 3> typeAndKind;
};

struct InlineOpResult : public OpResultImpl {
  InlineOpResult(Type type, unsigned resultNo) : OpResultImpl(type, resultNo) {
    assert(resultNo < getMaxInlineResults());
  }

  static bool classof(const OpResultImpl *value) {
    return value->getKind() != getMaxInlineResults();
  }
};

struct OutOfLineOpResult : public OpResultImpl {
  OutOfLineOpResult(Type type, uint64_t outOfLineIndex)
      : OpResultImpl(type, getMaxInlineResults()),
        outOfLineIndex(outOfLineIndex) {}

  static bool classof(const OpResultImpl *value) {
    return value->getKind() == getMaxInlineResults();
  }

  uint64_t outOfLineIndex;
};

inline unsigned OpResultImpl::getResultNumber() const {
  if (const auto *result = dyn_cast<OutOfLineOpResult>(this))
    return getMaxInlineResults() + result->outOfLineIndex;
  return getKind();
}
} // namespace detail

/// A typed output slot on an instruction. Its address identifies both the
/// child instruction and the result selected by the parent.
class OpResult {
public:
  OpResult() = default;
  OpResult(std::nullptr_t) {}
  OpResult(Instruction *instruction);

  explicit operator bool() const { return impl != nullptr; }
  bool operator==(OpResult other) const { return impl == other.impl; }
  bool operator!=(OpResult other) const { return !(*this == other); }

  Instruction *getOwner() const { return impl->getOwner(); }
  unsigned getResultNumber() const { return impl->getResultNumber(); }
  Type getType() const { return impl->getType(); }
  BIRContext *getContext() const { return getType().getContext(); }

  using use_iterator = ValueUseIterator<OpOperand>;
  using use_range = llvm::iterator_range<use_iterator>;
  using user_iterator = ValueUserIterator<use_iterator, OpOperand>;
  using user_range = llvm::iterator_range<user_iterator>;

  use_iterator use_begin() const { return impl->use_begin(); }
  use_iterator use_end() const { return impl->use_end(); }
  use_range getUses() const { return impl->getUses(); }
  user_iterator user_begin() const { return impl->user_begin(); }
  user_iterator user_end() const { return impl->user_end(); }
  user_range getUsers() const { return impl->getUsers(); }
  bool hasOneUse() const { return impl->hasOneUse(); }
  bool use_empty() const { return impl->use_empty(); }

  /// Redirect every parent edge to a result of the same type.
  void replaceAllUsesWith(OpResult replacement) const;

  static unsigned getNumInline(unsigned count) {
    return std::min(count, detail::OpResultImpl::getMaxInlineResults());
  }
  static unsigned getNumTrailing(unsigned count) {
    return count - getNumInline(count);
  }

private:
  explicit OpResult(detail::OpResultImpl *impl) : impl(impl) {}
  detail::OpResultImpl *impl = nullptr;
  friend class Instruction;
  friend class OpOperand;
  friend class ResultRange;
  friend class ValueRange;
};

namespace detail {
template <typename Ty>
struct TypedValue : OpResult {
  using ValueType = Ty;
  TypedValue() = default;
  TypedValue(std::nullptr_t) {}
  explicit TypedValue(OpResult value) : OpResult(value) {
    assert((!value || classof(value)) && "incompatible result type");
  }

  static bool classof(OpResult value) { return isa<Ty>(value.getType()); }
  Ty getType() const { return cast<Ty>(OpResult::getType()); }
};
} // namespace detail

/// A result with a statically known type class. The selected slot and its
/// use list are shared with the untyped handle.
template <typename Ty>
using TypedValue = std::conditional_t<std::is_same_v<Ty, Type>, OpResult,
                                      detail::TypedValue<Ty>>;

/// A single operand occurrence. Repeated children have distinct uses.
class OpOperand : public IROperand<OpOperand, OpResult> {
public:
  static IRObjectWithUseList<OpOperand> *getUseList(OpResult value) {
    return value.impl;
  }

  /// Return the position of this operand in its owning instruction.
  unsigned getOperandNumber() const;
  void set(OpResult value);

private:
  using IROperand<OpOperand, OpResult>::IROperand;
  friend class detail::OperandStorage;
};
} // namespace bir

namespace llvm {
template <typename To, typename From>
struct CastInfo<To, From,
                std::enable_if_t<std::is_base_of_v<bir::OpResult, From> &&
                                 std::is_base_of_v<bir::OpResult, To>>>
    : NullableValueCastFailed<To>,
      DefaultDoCastIfPossible<To, From, CastInfo<To, From>> {
  static bool isPossible(bir::OpResult value) {
    if constexpr (std::is_base_of_v<To, From>)
      return true;
    else
      return To::classof(value);
  }
  static To doCast(bir::OpResult value) { return To(value); }
};
} // namespace llvm

#endif // BIR_IR_VALUE_H
