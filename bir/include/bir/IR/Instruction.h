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
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/TrailingObjects.h"

namespace bir {
/// The immutable node in an expression tree. Result types and compact child
/// references follow the header in the context's arena.
class Instruction final
    : private llvm::TrailingObjects<Instruction, Type, uint32_t> {
public:
  Instruction(const Instruction &) = delete;
  Instruction &operator=(const Instruction &) = delete;

  static Instruction *create(const InstructionState &state);

  BIRContext *getContext() const { return name.getContext(); }
  TypeID getTypeID() const { return name.getTypeID(); }
  InstructionName getName() const { return name; }

  template <template <typename> class Trait>
  bool hasTrait() const {
    return name.hasTrait<Trait>();
  }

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
  Instruction(InstructionName name, unsigned numOperands, unsigned numResults)
      : name(name), numOperands(numOperands), numResults(numResults) {}

  size_t numTrailingObjects(OverloadToken<Type>) const { return numResults; }

  InstructionName name;
  uint32_t firstResult;
  uint32_t numOperands;
  uint32_t numResults;

  friend TrailingObjects;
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
