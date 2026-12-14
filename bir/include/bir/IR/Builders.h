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
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/Instruction.h"

namespace bir {
class Builder {
public:
  explicit Builder(BIRContext *context) : context(context) {}

  BIRContext *getContext() const { return context; }

  IntegerType getI1Type();
  IntegerType getI2Type();
  IntegerType getI4Type();
  IntegerType getI8Type();
  IntegerType getI16Type();
  IntegerType getI32Type();
  IntegerType getI64Type();
  IntegerType getIntegerType(unsigned width);
  NoneType getNoneType();

  /// Get or construct an instance of the type `Ty` with provided arguments.
  template <typename Ty, typename... Args>
  Ty getType(Args &&...args) {
    return Ty::get(context, std::forward<Args>(args)...);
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
};
} // namespace bir

#endif // BIR_IR_BUILDERS_H
