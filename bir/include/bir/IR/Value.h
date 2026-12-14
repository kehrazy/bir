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
#include "llvm/ADT/PointerIntPair.h"

namespace bir {
class Instruction;

namespace detail {
/// The low bits of the type encode the first seven result numbers. The
/// remaining tag denotes a slot whose index follows the common header.
class alignas(8) OpResultImpl {
public:
  Type getType() const { return typeAndKind.getPointer(); }
  unsigned getKind() const { return typeAndKind.getInt(); }
  Instruction *getOwner() const;
  unsigned getResultNumber() const;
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
};
} // namespace bir

#endif // BIR_IR_VALUE_H
