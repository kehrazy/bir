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
  struct Listener {
    virtual ~Listener() = default;
    virtual void notifyInstructionCreated(Instruction *inst) {}
  };

  explicit OpBuilder(BIRContext *context, Listener *listener = nullptr)
      : Builder(context), listener(listener) {}

  Listener *getListener() const { return listener; }
  void setListener(Listener *newListener) { listener = newListener; }

  Instruction *create(const InstructionState &state) {
    assert(state.name.getContext() == getContext() && "foreign instruction");
    Instruction *inst = Instruction::create(state);
    if (listener)
      listener->notifyInstructionCreated(inst);
    return inst;
  }

  template <typename OpTy, typename... Args>
  OpTy create(Args &&...args) {
    return OpTy::create(*this, std::forward<Args>(args)...);
  }

  /// Verify the instruction before exposing it to clients. On failure,
  /// undo its operand uses without notifying the listener.
  FailureOr<Instruction *> createChecked(const InstructionState &state) {
    if (state.name.getContext() != getContext())
      return failure();
    for (OpResult operand : state.operands)
      if (!operand || operand.getContext() != getContext())
        return failure();
    for (Type type : state.types)
      if (!type || type.getContext() != getContext())
        return failure();
    Instruction *inst = Instruction::create(state);
    if (failed(inst->verifyInvariants())) {
      inst->erase();
      return failure();
    }
    if (listener)
      listener->notifyInstructionCreated(inst);
    return inst;
  }

  template <typename OpTy, typename... Args>
  FailureOr<OpTy> createChecked(Args &&...args) {
    InstructionState state(InstructionName::get<OpTy>(getContext()));
    OpTy::build(*this, state, std::forward<Args>(args)...);
    auto inst = createChecked(state);
    if (failed(inst))
      return failure();
    return cast<OpTy>(*inst);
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

private:
  Listener *listener;
};
} // namespace bir

#endif // BIR_IR_BUILDERS_H
