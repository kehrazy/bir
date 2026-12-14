//===- Instruction.h - Arena-allocated instructions -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTION_H
#define BIR_IR_INSTRUCTION_H

#include "bir/IR/InstructionSupport.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/Support/TrailingObjects.h"

namespace bir {
/// Results precede the instruction in reverse order. Operands follow it in
/// source order. Growing the operand list beyond the inline capacity moves
/// just the operands out of line. The instruction and its results stay put.
class alignas(8) Instruction final
    : private llvm::TrailingObjects<Instruction, detail::OperandStorage,
                                    OpOperand> {
public:
  Instruction(const Instruction &) = delete;
  Instruction &operator=(const Instruction &) = delete;

  static Instruction *create(const InstructionState &state);

  /// Unlink this instruction and release its storage. The instruction must
  /// have no users. The arena retains its address until context destruction.
  void erase();
  bool isErased() const { return erased; }

  BIRContext *getContext() const { return name.getContext(); }
  TypeID getTypeID() const { return name.getTypeID(); }
  InstructionName getName() const { return name; }

  template <template <typename> class Trait>
  bool hasTrait() const {
    return name.hasTrait<Trait>();
  }

  /// Check this instruction's traits and custom verifier.
  LogicalResult verifyInvariants() { return name.verifyInvariants(this); }

  unsigned getNumOperands() const {
    return LLVM_LIKELY(hasOperandStorage) ? getOperandStorage().size() : 0;
  }
  MutableArrayRef<OpOperand> getOpOperands() {
    if (LLVM_LIKELY(hasOperandStorage))
      return getOperandStorage().getOperands();
    return {};
  }
  OpOperand &getOpOperand(unsigned index) { return getOpOperands()[index]; }
  OpResult getOperand(unsigned index) { return getOpOperand(index).get(); }
  Instruction *getChild(unsigned index) { return getOperand(index).getOwner(); }
  using operand_range = OperandRange;
  using operand_iterator = operand_range::iterator;
  operand_range getOperands() {
    auto operands = getOpOperands();
    return {operands.data(), static_cast<ptrdiff_t>(operands.size())};
  }
  operand_iterator operand_begin() { return getOperands().begin(); }
  operand_iterator operand_end() { return getOperands().end(); }
  auto getOperandTypes() { return getOperands().getTypes(); }
  void setOperand(unsigned index, OpResult value) {
    getOpOperand(index).set(value);
  }
  void setOperands(ArrayRef<OpResult> operands);
  void setOperands(unsigned start, unsigned length,
                   ArrayRef<OpResult> operands);
  void insertOperands(unsigned index, ArrayRef<OpResult> operands) {
    setOperands(index, /*length=*/0, operands);
  }
  void eraseOperand(unsigned index) { eraseOperands(index, 1); }
  void eraseOperands(unsigned index, unsigned length) {
    if (length)
      getOperandStorage().eraseOperands(index, length);
  }
  void eraseOperands(const llvm::BitVector &eraseIndices);
  void dropAllReferences();

  unsigned getNumResults() const { return numResults; }
  OpResult getResult(unsigned index) {
    assert(index < numResults && "invalid result number");
    unsigned maxInline = detail::OpResultImpl::getMaxInlineResults();
    if (index < maxInline)
      return OpResult(getInlineOpResult(index));
    return OpResult(getOutOfLineOpResult(index - maxInline));
  }
  using result_range = ResultRange;
  using result_iterator = result_range::iterator;
  result_range getResults() {
    return result_range(numResults ? getInlineOpResult(0) : nullptr,
                        numResults);
  }
  result_iterator result_begin() { return getResults().begin(); }
  result_iterator result_end() { return getResults().end(); }
  auto getResultTypes() { return getResults().getTypes(); }
  bool use_empty() { return getResults().use_empty(); }
  Type getResultType(unsigned index) { return getResult(index).getType(); }
  Type getType() {
    assert(numResults == 1 && "expected a single result");
    return getResultType(0);
  }

private:
  Instruction(InstructionName name, bool hasOperandStorage, unsigned numResults)
      : name(name), numResults(numResults),
        hasOperandStorage(hasOperandStorage), erased(false) {}

  ~Instruction();
  void destroy();

  static size_t prefixAllocSize(unsigned numOutOfLine, unsigned numInline) {
    return sizeof(detail::OutOfLineOpResult) * numOutOfLine +
           sizeof(detail::InlineOpResult) * numInline;
  }
  detail::InlineOpResult *getInlineOpResult(unsigned number) {
    return reinterpret_cast<detail::InlineOpResult *>(this) - number - 1;
  }
  detail::OutOfLineOpResult *getOutOfLineOpResult(unsigned number) {
    auto *end =
        getInlineOpResult(detail::OpResultImpl::getMaxInlineResults() - 1);
    return reinterpret_cast<detail::OutOfLineOpResult *>(end) - number - 1;
  }

  detail::OperandStorage &getOperandStorage() {
    assert(hasOperandStorage && "expected operand storage");
    return *getTrailingObjects<detail::OperandStorage>();
  }
  const detail::OperandStorage &getOperandStorage() const {
    assert(hasOperandStorage && "expected operand storage");
    return *getTrailingObjects<detail::OperandStorage>();
  }

  InstructionName name;
  uint32_t numResults;
  bool hasOperandStorage : 1;
  bool erased : 1;

  friend TrailingObjects;
  size_t numTrailingObjects(OverloadToken<detail::OperandStorage>) const {
    return hasOperandStorage ? 1 : 0;
  }
};
} // namespace bir

namespace llvm {
template <typename T>
struct CastInfo<T, ::bir::Instruction *>
    : ValueFromPointerCast<T, ::bir::Instruction,
                           CastInfo<T, ::bir::Instruction *>> {
  static bool isPossible(::bir::Instruction *inst) { return T::classof(inst); }
};

template <typename T>
struct CastInfo<T, const ::bir::Instruction *>
    : ConstStrippingForwardingCast<T, const ::bir::Instruction *,
                                   CastInfo<T, ::bir::Instruction *>> {};

template <typename T>
struct CastInfo<T, ::bir::Instruction>
    : NullableValueCastFailed<T>,
      DefaultDoCastIfPossible<T, ::bir::Instruction &,
                              CastInfo<T, ::bir::Instruction>> {
  static bool isPossible(::bir::Instruction &inst) { return T::classof(&inst); }
  static T doCast(::bir::Instruction &inst) { return T(&inst); }
};

template <typename T>
struct CastInfo<T, const ::bir::Instruction>
    : ConstStrippingForwardingCast<T, const ::bir::Instruction,
                                   CastInfo<T, ::bir::Instruction>> {};
} // namespace llvm

#endif // BIR_IR_INSTRUCTION_H
