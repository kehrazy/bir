//===- Builders.h - Expression builders -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILDERS_H
#define BIR_IR_BUILDERS_H

#include "bir/IR/BIRContext.h"
#include "bir/IR/Instruction.h"

namespace bir {
class Builder {
public:
  explicit Builder(BIRContext *context) : context(context) {}

  BIRContext *getContext() const { return context; }

  IntegerType getIntegerType(unsigned width) const {
    return IntegerType::get(context, width);
  }

private:
  BIRContext *context;
};

class OpBuilder : public Builder {
public:
  using Builder::Builder;

  Instruction *create(const InstructionState &state) {
    assert(state.name.getContext() == getContext() && "foreign instruction");
    return Instruction::create(state);
  }

  template <typename OpTy>
  OpTy create(ArrayRef<Type> resultTypes, ArrayRef<OpResult> operands) {
    static_assert(sizeof(OpTy) == sizeof(Instruction *),
                  "operation classes must not have data members");
    InstructionState state(InstructionName::get<OpTy>(getContext()));
    state.addTypes(resultTypes);
    state.addOperands(operands);
    return OpTy(create(state));
  }
};
} // namespace bir

#endif // BIR_IR_BUILDERS_H
