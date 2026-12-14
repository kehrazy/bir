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
#include "bir/IR/Expression.h"
#include "bir/IR/Instruction.h"

namespace bir {
class Builder {
public:
  explicit Builder(BIRContext *context) : context(context) {}

  BIRContext *getContext() const { return context; }

  /// Construct a native operation. Expression arguments become compact
  /// operands. All children must belong to this builder's context.
  template <typename Op, typename... Args>
  Expr create(Args &&...args) {
    auto *op =
        context->create<Op>(Op{getArgument(std::forward<Args>(args))...});
    return context->appendExpression(context->bind(*op));
  }

private:
  template <typename T>
  decltype(auto) getArgument(T &&arg) {
    if constexpr (std::is_same_v<std::decay_t<T>, Expr>) {
      assert(arg.getContext() == context && "expected a local expression");
      return arg.operand;
    } else {
      static_assert(!std::is_same_v<std::decay_t<T>, Operand>,
                    "pass a resolved expression to the builder");
      return std::forward<T>(arg);
    }
  }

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
