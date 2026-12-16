//===- SSAValue.h - Storage SSA values and operands -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_SSAVALUE_H
#define BIR_ANALYSIS_SSAVALUE_H

#include "bir/Analysis/ControlFlowGraph.h"
#include "llvm/ADT/PointerUnion.h"

namespace bir {
class SSAInfo;
struct SSAAccess;
class SSAOperand;
namespace detail {
struct SSAOpStorage;

/// As in ValueImpl, store the kind in the spare low bits of the handle.
/// Memory has no named storage and is distinguished by a null key.
struct SSAValueImpl : IRObjectWithUseList<SSAOperand> {
  enum Kind { LiveIn, BlockArgument, Result, Clobber };
  using Owner = llvm::PointerUnion<const SSAAccess *, CFGBlock *>;
  SSAValueImpl(Kind kind, Value storage, Owner owner, unsigned number,
               unsigned version)
      : storageAndKind(storage, kind), owner(owner), number(number),
        version(version) {}
  llvm::PointerIntPair<Value, 2, Kind> storageAndKind;
  Owner owner;
  unsigned number;
  unsigned version;
};
} // namespace detail

/// A version of storage. Expression results already have identity and
/// use lists in BIR and remain ordinary OpResults.
class SSAValue {
public:
  using Impl = detail::SSAValueImpl;
  constexpr SSAValue(Impl *impl = nullptr) : impl(impl) {}
  explicit operator bool() const { return impl; }
  bool operator==(SSAValue other) const { return impl == other.impl; }
  bool operator!=(SSAValue other) const { return impl != other.impl; }

  Impl *getImpl() const { return impl; }
  Value getStorage() const { return impl->storageAndKind.getPointer(); }
  unsigned getVersion() const { return impl->version; }
  bool isMemory() const { return !getStorage(); }
  /// A direct assignment has the type of the written view. Incoming values
  /// and implicit updates retain the storage type. Memory has no value type.
  Type getType() const;

  /// Return the source expression of a direct store to this result. Other
  /// effects of the same instruction do not carry the stored value.
  Value getStoredValue() const;
  bool isLiveIn() const { return getKind() == Impl::LiveIn; }
  bool isClobber() const { return getKind() == Impl::Clobber; }

  /// Return the producer of a result, or null for incoming values.
  Instruction *getOwner() const;
  template <typename OpTy>
  OpTy getOwner() const {
    return dyn_cast_if_present<OpTy>(getOwner());
  }

  using use_iterator = Impl::use_iterator;
  using use_range = Impl::use_range;
  use_iterator use_begin() const { return impl->use_begin(); }
  use_iterator use_end() const { return impl->use_end(); }
  use_range getUses() const { return impl->getUses(); }
  bool use_empty() const { return impl->use_empty(); }
  bool hasOneUse() const { return impl->hasOneUse(); }

  /// Synthetic edges have uses but no instruction user.
  auto getUsers() const {
    return llvm::make_filter_range(
        impl->getUsers(), [](Instruction *op) { return op != nullptr; });
  }

protected:
  Impl::Kind getKind() const { return impl->storageAndKind.getInt(); }
  Impl *impl;
};

class SSABlockArgument : public SSAValue {
public:
  using SSAValue::SSAValue;
  static bool classof(SSAValue value) {
    return value.getImpl()->storageAndKind.getInt() == Impl::BlockArgument;
  }
  CFGBlock *getOwner() const;
  unsigned getArgNumber() const { return impl->number; }
};

class SSAOpResult : public SSAValue {
public:
  using SSAValue::SSAValue;
  static bool classof(SSAValue value) { return value.getOwner() != nullptr; }
  unsigned getResultNumber() const { return impl->number; }
  /// The exact effect producing this result, including implicit clobbers.
  const SSAAccess &getAccess() const;
};

/// One use of a storage version. A successor operand records the exact
/// block argument it supplies, including on an implicit fallthrough edge.
class SSAOperand final : public IROperand<SSAOperand, SSAValue> {
public:
  SSABlockArgument getArgument() const { return argument; }
  CFGBlock *getPredecessor() const { return argument ? predecessor : nullptr; }
  /// A successor operand has no corresponding storage access.
  const SSAAccess *getAccess() const { return argument ? nullptr : access; }
  unsigned getOperandNumber() const;

private:
  friend class SSAInfo;
  friend struct detail::SSAOpStorage;
  friend class IROperand<SSAOperand, SSAValue>;
  explicit SSAOperand(const SSAAccess &effect);
  SSAOperand(Instruction *op, SSAValue value, CFGBlock *pred,
             SSABlockArgument arg)
      : IROperand(op, value), argument(arg), predecessor(pred) {}
  static SSAValue::Impl *getUseList(SSAValue value) { return value.getImpl(); }
  using IROperand::drop;
  using IROperand::set;
  SSABlockArgument argument;
  union {
    CFGBlock *predecessor;
    const SSAAccess *access;
  };
};

/// Index storage operands directly in the trailing use list, just as
/// OperandRange indexes the original instruction's operand slots.
class SSAOperandRange final
    : public llvm::detail::indexed_accessor_range_base<
          SSAOperandRange, const SSAOperand *, SSAValue, SSAValue, SSAValue> {
public:
  using RangeBaseT::RangeBaseT;
  auto getTypes() const {
    return llvm::map_range(*this,
                           [](SSAValue value) { return value.getType(); });
  }

private:
  static const SSAOperand *offset_base(const SSAOperand *base,
                                       ptrdiff_t index) {
    return base + index;
  }
  static SSAValue dereference_iterator(const SSAOperand *base,
                                       ptrdiff_t index) {
    return base[index].get();
  }
  friend RangeBaseT;
};

static_assert(sizeof(SSAValue) == sizeof(void *));
} // namespace bir

namespace llvm {
template <>
struct DenseMapInfo<bir::SSAValue> {
  static unsigned getHashValue(bir::SSAValue val) {
    return llvm::hash_value(val.getImpl());
  }
  static bool isEqual(bir::SSAValue lhs, bir::SSAValue rhs) {
    return lhs == rhs;
  }
};

template <typename To>
struct CastInfo<To, bir::SSAValue>
    : NullableValueCastFailed<To>,
      DefaultDoCastIfPossible<To, bir::SSAValue, CastInfo<To, bir::SSAValue>> {
  static bool isPossible(bir::SSAValue value) { return To::classof(value); }
  static To doCast(bir::SSAValue value) { return To(value.getImpl()); }
};
template <typename To>
struct CastInfo<To, const bir::SSAValue> : CastInfo<To, bir::SSAValue> {};
} // namespace llvm

#endif // BIR_ANALYSIS_SSAVALUE_H
