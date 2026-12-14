//===- Instruction.h - Arena-allocated instructions -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTION_H
#define BIR_IR_INSTRUCTION_H

#include "bir/IR/Types.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/TrailingObjects.h"

namespace bir {
class Instruction;
class OpBuilder;

/// A particular output of a child instruction. The slot number belongs to
/// the edge, so two operands can select different outputs of the same child.
class Result {
public:
  Result(Instruction *instruction);

  Instruction *getInstruction() const { return instruction; }
  unsigned getResultNumber() const { return number; }
  Type getType() const;

  bool operator==(Result other) const {
    return instruction == other.instruction && number == other.number;
  }
  bool operator!=(Result other) const { return !(*this == other); }

private:
  Result(Instruction *instruction, unsigned number)
      : instruction(instruction), number(number) {}

  Instruction *instruction;
  unsigned number;
  friend class Instruction;
};

/// The immutable node in an expression tree. Result types and compact child
/// references follow the header in the context's arena.
class Instruction final
    : private llvm::TrailingObjects<Instruction, Type, uint32_t> {
public:
  Instruction(const Instruction &) = delete;
  Instruction &operator=(const Instruction &) = delete;

  BIRContext *getContext() const;
  TypeID getTypeID() const;
  StringRef getName() const;

  unsigned getNumOperands() const { return numOperands; }
  Result getOperandResult(unsigned index) const;
  Instruction *getOperand(unsigned index) const {
    return getOperandResult(index).getInstruction();
  }

  unsigned getNumResults() const { return numResults; }
  Result getResult(unsigned index) {
    assert(index < numResults && "invalid result number");
    return Result(this, index);
  }
  ArrayRef<Type> getResultTypes() const {
    return getTrailingObjects<Type>(numResults);
  }
  Type getResultType(unsigned index) const { return getResultTypes()[index]; }
  Type getType() const {
    assert(numResults == 1 && "expected a single result");
    return getResultType(0);
  }

private:
  struct AbstractInstruction;
  Instruction(AbstractInstruction *info, uint32_t firstResult,
              unsigned numOperands, unsigned numResults)
      : info(info), firstResult(firstResult), numOperands(numOperands),
        numResults(numResults) {}

  static Instruction *create(BIRContext *context, TypeID typeID, StringRef name,
                             ArrayRef<Type> resultTypes,
                             ArrayRef<Result> operands);

  size_t numTrailingObjects(OverloadToken<Type>) const { return numResults; }

  AbstractInstruction *info;
  uint32_t firstResult;
  uint32_t numOperands;
  uint32_t numResults;

  friend TrailingObjects;
  friend class BIRContextImpl;
  friend class OpBuilder;
};

inline Result::Result(Instruction *instruction) : Result(instruction, 0) {
  assert(instruction && instruction->getNumResults() == 1 &&
         "expected a single result");
}

inline Type Result::getType() const {
  return instruction->getResultType(number);
}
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
