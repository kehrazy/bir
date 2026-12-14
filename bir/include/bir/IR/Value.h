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
#include "llvm/ADT/SmallPtrSet.h"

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
  void setType(Type type) { typeAndKind.setPointer(type); }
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

/// A pointer-sized reference to a typed result of a child instruction.
/// Multiple operands may select the same slot, including within a single
/// parent.
class Value {
public:
  constexpr Value(detail::OpResultImpl *impl = nullptr) : impl(impl) {}

  constexpr Value(std::nullptr_t) : impl(nullptr) {}
  Value(Instruction *inst);

  explicit operator bool() const { return impl; }
  bool operator==(const Value &other) const { return impl == other.impl; }
  bool operator!=(const Value &other) const { return !(*this == other); }

  /// Return the type of this value.
  Type getType() const { return impl->getType(); }

  /// Return the context of this result's type.
  BIRContext *getContext() const { return getType().getContext(); }

  /// Mutate the type of this Value to be of the specified type.
  ///
  /// Note that this is an extremely dangerous operation which can create
  /// completely invalid IR very easily.  It is strongly recommended that you
  /// recreate IR objects with the right types instead of mutating them in
  /// place.
  void setType(Type newType) { impl->setType(newType); }

  /// Return the instruction that owns this slot.
  Instruction *getDefiningOp() const { return impl->getOwner(); }

  /// If this value is the result of an operation of type OpTy, return the
  /// operation that defines it.
  template <typename OpTy>
  OpTy getDefiningOp() const {
    return llvm::dyn_cast_if_present<OpTy>(getDefiningOp());
  }

  //===--------------------------------------------------------------------===//
  // UseLists
  //===--------------------------------------------------------------------===//

  /// Drop all uses of this object from their respective owners.
  void dropAllUses() { return impl->dropAllUses(); }

  /// Redirect all uses of this value to the replacement.
  void replaceAllUsesWith(Value newValue) {
    impl->replaceAllUsesWith(newValue);
  }

  /// Replace all uses of 'this' value with 'newValue', updating anything in the
  /// IR that uses 'this' to use the other value instead except if the user is
  /// listed in 'exceptions' .
  void
  replaceAllUsesExcept(Value newValue,
                       const llvm::SmallPtrSetImpl<Instruction *> &exceptions);

  /// Replace all uses of 'this' value with 'newValue', updating anything in the
  /// IR that uses 'this' to use the other value instead except if the user is
  /// 'exceptedUser'.
  void replaceAllUsesExcept(Value newValue, Instruction *exceptedUser);

  /// Replace all uses of 'this' value with 'newValue' if the given callback
  /// returns true. Returns whether any uses were replaced.
  bool replaceUsesWithIf(Value newValue,
                         llvm::function_ref<bool(OpOperand &)> shouldReplace);

  /// Shuffle the use list order according to the provided indices. It is
  /// responsibility of the caller to make sure that the indices map the current
  /// use-list chain to another valid use-list chain.
  void shuffleUseList(ArrayRef<unsigned> indices);

  //===--------------------------------------------------------------------===//
  // Uses

  /// This class implements an iterator over the uses of a value.
  using use_iterator = ValueUseIterator<OpOperand>;
  using use_range = llvm::iterator_range<use_iterator>;

  use_iterator use_begin() const { return impl->use_begin(); }
  use_iterator use_end() const { return use_iterator(); }

  /// Returns a range of all uses, which is useful for iterating over all uses.
  use_range getUses() const { return {use_begin(), use_end()}; }

  /// This method computes the number of uses of this Value.
  ///
  /// This is a linear time operation.  Use hasOneUse, hasNUses, or
  /// hasNUsesOrMore to check for specific values.
  unsigned getNumUses() const;

  /// Returns true if this value has exactly one use.
  bool hasOneUse() const { return impl->hasOneUse(); }

  /// Return true if this Value has exactly n uses.
  bool hasNUses(unsigned n) const;

  /// Return true if this value has n uses or more.
  ///
  /// This is logically equivalent to getNumUses() >= N.
  bool hasNUsesOrMore(unsigned n) const;

  /// Returns true if this value has no uses.
  bool use_empty() const { return impl->use_empty(); }

  //===--------------------------------------------------------------------===//
  // Users

  using user_iterator = ValueUserIterator<use_iterator, OpOperand>;
  using user_range = llvm::iterator_range<user_iterator>;

  user_iterator user_begin() const { return use_begin(); }
  user_iterator user_end() const { return use_end(); }
  user_range getUsers() const { return {user_begin(), user_end()}; }

  //===--------------------------------------------------------------------===//
  // Utilities
  //===--------------------------------------------------------------------===//

  /// Methods for supporting PointerLikeTypeTraits.
  void *getAsOpaquePointer() const { return impl; }
  static Value getFromOpaquePointer(const void *pointer) {
    return reinterpret_cast<detail::OpResultImpl *>(
        const_cast<void *>(pointer));
  }
  detail::OpResultImpl *getImpl() const { return impl; }

  friend ::llvm::hash_code hash_value(Value arg);

protected:
  /// A pointer to the internal implementation of the value.
  detail::OpResultImpl *impl;
};

/// This class represents an operand of an operation. Instances of this class
/// contain a reference to a specific `Value`.
class OpOperand : public IROperand<OpOperand, Value> {
public:
  /// Provide the use list that is attached to the given value.
  static IRObjectWithUseList<OpOperand> *getUseList(Value value) {
    return value.getImpl();
  }

  /// Return which operand this is in the OpOperand list of the instruction.
  unsigned getOperandNumber() const;

  /// Set the current value being used by this operand.
  void assign(Value value) { set(value); }

private:
  /// Keep the constructor private and accessible to the OperandStorage class
  /// only to avoid hard-to-debug typo/programming mistakes.
  friend class detail::OperandStorage;
  using IROperand<OpOperand, Value>::IROperand;
};

//===----------------------------------------------------------------------===//
// OpResult
//===----------------------------------------------------------------------===//

namespace detail {
/// TypedValue is a Value with a statically known type.
/// TypedValue can be null/empty
template <typename Ty>
struct TypedValue : Value {
  using Value::Value;
  using ValueType = Ty;

  static bool classof(Value value) { return llvm::isa<Ty>(value.getType()); }

  /// TypedValue<B> can implicitly convert to TypedValue<A> if B is assignable
  /// to A.
  template <typename ToTy,
            typename = typename std::enable_if<std::is_assignable<
                typename ToTy::ValueType &, Ty>::value>::type>
  operator ToTy() const {
    return llvm::cast<ToTy>(*this);
  }

  /// Return the known Type
  Ty getType() const { return llvm::cast<Ty>(Value::getType()); }
  void setType(Ty ty) { Value::setType(ty); }
};
} // namespace detail

class OpResult : public Value {
public:
  using Value::Value;

  static bool classof(Value value) { return true; }

  /// Returns the operation that owns this result.
  Instruction *getOwner() const { return getImpl()->getOwner(); }

  /// Returns the number of this result.
  unsigned getResultNumber() const { return getImpl()->getResultNumber(); }

private:
  static unsigned getNumInline(unsigned count) {
    return std::min(count, detail::OpResultImpl::getMaxInlineResults());
  }
  static unsigned getNumTrailing(unsigned count) {
    return count - getNumInline(count);
  }

  friend class Instruction;
};

/// Make Value hashable.
inline ::llvm::hash_code hash_value(Value arg) {
  return ::llvm::hash_value(arg.getImpl());
}

template <typename Ty>
using TypedValue = std::conditional_t<std::is_same_v<Ty, bir::Type>, bir::Value,
                                      detail::TypedValue<Ty>>;
} // namespace bir

namespace llvm {
template <>
struct DenseMapInfo<bir::Value> {
  static unsigned getHashValue(bir::Value val) { return bir::hash_value(val); }
  static bool isEqual(bir::Value lhs, bir::Value rhs) { return lhs == rhs; }
};
template <>
struct DenseMapInfo<bir::OpResult> : public DenseMapInfo<bir::Value> {};
template <typename T>
struct DenseMapInfo<bir::detail::TypedValue<T>>
    : public DenseMapInfo<bir::Value> {};

/// Allow stealing the low bits of a value.
template <>
struct PointerLikeTypeTraits<bir::Value> {
public:
  static inline void *getAsVoidPointer(bir::Value value) {
    return const_cast<void *>(value.getAsOpaquePointer());
  }
  static inline bir::Value getFromVoidPointer(void *pointer) {
    return bir::Value::getFromOpaquePointer(pointer);
  }
  enum {
    NumLowBitsAvailable =
        PointerLikeTypeTraits<bir::detail::OpResultImpl *>::NumLowBitsAvailable
  };
};
template <>
struct PointerLikeTypeTraits<bir::OpResult>
    : public PointerLikeTypeTraits<bir::Value> {
public:
  static inline bir::OpResult getFromVoidPointer(void *pointer) {
    return reinterpret_cast<bir::detail::OpResultImpl *>(pointer);
  }
};
template <typename T>
struct PointerLikeTypeTraits<bir::detail::TypedValue<T>>
    : public PointerLikeTypeTraits<bir::Value> {
public:
  static inline bir::detail::TypedValue<T> getFromVoidPointer(void *pointer) {
    return reinterpret_cast<bir::detail::OpResultImpl *>(pointer);
  }
};

/// Add support for llvm style casts. We provide a cast between To and From if
/// From is bir::Value or derives from it.
template <typename To, typename From>
struct CastInfo<
    To, From,
    std::enable_if_t<std::is_same_v<bir::Value, std::remove_const_t<From>> ||
                     std::is_base_of_v<bir::Value, From>>>
    : NullableValueCastFailed<To>,
      DefaultDoCastIfPossible<To, From, CastInfo<To, From>> {
  static inline bool isPossible(bir::Value ty) {
    /// Return a constant true instead of a dynamic true when casting to self or
    /// up the hierarchy.
    if constexpr (std::is_base_of_v<To, From>) {
      return true;
    } else {
      return To::classof(ty);
    }
  }
  static inline To doCast(bir::Value value) { return To(value.getImpl()); }
};
} // namespace llvm

#endif // BIR_IR_VALUE_H
