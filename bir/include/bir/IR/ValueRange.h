//===- ValueRange.h - Operand and result ranges -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_VALUERANGE_H
#define BIR_IR_VALUERANGE_H

#include "bir/IR/Value.h"
#include "llvm/ADT/PointerUnion.h"

namespace bir {
/// A view into an instruction's operands. Resizing the operands may
/// invalidate this range.
class OperandRange final
    : public llvm::detail::indexed_accessor_range_base<
          OperandRange, OpOperand *, OpResult, OpResult, OpResult> {
public:
  using RangeBaseT::RangeBaseT;

  auto getTypes() const {
    return llvm::map_range(*this,
                           [](OpResult result) { return result.getType(); });
  }

  /// Return the operand index of the first element of this range. The range
  /// must not be empty.
  unsigned getBeginOperandIndex() const {
    assert(!empty() && "range must not be empty");
    return base->getOperandNumber();
  }

private:
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static OpOperand *offset_base(OpOperand *object, ptrdiff_t index) {
    return object + index;
  }
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static OpResult dereference_iterator(OpOperand *object, ptrdiff_t index) {
    return object[index].get();
  }

  /// Allow access to `offset_base` and `dereference_iterator`.
  friend RangeBaseT;
};

/// A view into the results preceding an instruction.
class ResultRange final
    : public llvm::detail::indexed_accessor_range_base<
          ResultRange, detail::OpResultImpl *, OpResult, OpResult, OpResult> {
public:
  using RangeBaseT::RangeBaseT;
  ResultRange(OpResult result) : ResultRange(result.impl, 1) {}

  auto getTypes() const {
    return llvm::map_range(*this,
                           [](OpResult result) { return result.getType(); });
  }

  bool use_empty() const {
    return llvm::all_of(*this,
                        [](OpResult result) { return result.use_empty(); });
  }

private:
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static detail::OpResultImpl *offset_base(detail::OpResultImpl *object,
                                           ptrdiff_t index) {
    return index ? object->getNextResultAtOffset(index) : object;
  }
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static OpResult dereference_iterator(detail::OpResultImpl *object,
                                       ptrdiff_t index) {
    return OpResult(offset_base(object, index));
  }

  /// Allow access to `offset_base` and `dereference_iterator`.
  friend RangeBaseT;
};

/// A non-owning range over operands, results, or an array of result handles.
class ValueRange final : public llvm::detail::indexed_accessor_range_base<
                             ValueRange,
                             llvm::PointerUnion<const OpResult *, OpOperand *,
                                                detail::OpResultImpl *>,
                             OpResult, OpResult, OpResult> {
public:
  /// The type representing the owner of a ValueRange. This is either a list of
  /// results, operands, or handles in a contiguous array.
  using OwnerT =
      llvm::PointerUnion<const OpResult *, OpOperand *, detail::OpResultImpl *>;

  using RangeBaseT::RangeBaseT;

  template <typename Arg,
            typename = std::enable_if_t<
                std::is_constructible<ArrayRef<OpResult>, Arg>::value &&
                !std::is_convertible<Arg, OpResult>::value>>
  ValueRange(Arg &&arg LLVM_LIFETIME_BOUND)
      : ValueRange(ArrayRef<OpResult>(std::forward<Arg>(arg))) {}
  ValueRange(const OpResult &value LLVM_LIFETIME_BOUND)
      : ValueRange(&value, /*count=*/1) {}
  ValueRange(const std::initializer_list<OpResult> &values LLVM_LIFETIME_BOUND)
      : ValueRange(ArrayRef<OpResult>(values)) {}
  ValueRange(llvm::iterator_range<OperandRange::iterator> values)
      : ValueRange(OperandRange(values)) {}
  ValueRange(llvm::iterator_range<ResultRange::iterator> values)
      : ValueRange(ResultRange(values)) {}
  ValueRange(ArrayRef<OpResult> values = {});
  ValueRange(OperandRange values);
  ValueRange(ResultRange values);
  auto getTypes() const {
    return llvm::map_range(*this,
                           [](OpResult result) { return result.getType(); });
  }

private:
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static OwnerT offset_base(const OwnerT &owner, ptrdiff_t index);
  /// See `llvm::detail::indexed_accessor_range_base` for details.
  static OpResult dereference_iterator(const OwnerT &owner, ptrdiff_t index);

  /// Allow access to `offset_base` and `dereference_iterator`.
  friend RangeBaseT;
};
} // namespace bir

#endif // BIR_IR_VALUERANGE_H
