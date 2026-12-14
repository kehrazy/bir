//===- OpDefinition.h - Typed views of instructions -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OPDEFINITION_H
#define BIR_IR_OPDEFINITION_H

#include "bir/IR/Instruction.h"

namespace bir {
/// Common pointer semantics of typed instructions and their interfaces.
class OpState {
public:
  explicit operator bool() const { return state != nullptr; }
  operator Instruction *() const { return state; }
  Instruction *operator->() const { return state; }
  Instruction *getInstruction() const { return state; }
  BIRContext *getContext() const { return state->getContext(); }

protected:
  explicit OpState(Instruction *state) : state(state) {}

private:
  Instruction *state;
};

/// Concrete operations supply a name and a set of traits. All instance data
/// belongs to the underlying instruction.
template <typename ConcreteType, template <typename> class... Traits>
class Op : public OpState, public Traits<ConcreteType>... {
public:
  using ConcreteOpType = ConcreteType;
  Op() : OpState(nullptr) {}
  Op(std::nullptr_t) : OpState(nullptr) {}
  explicit Op(Instruction *inst) : OpState(inst) {}

  static bool classof(Instruction *inst) {
    return inst->getTypeID() == TypeID::get<ConcreteType>();
  }

  template <template <typename> class Trait>
  static constexpr bool hasTrait() {
    return llvm::is_one_of<Trait<ConcreteType>, Traits<ConcreteType>...>::value;
  }
};
} // namespace bir

#endif // BIR_IR_OPDEFINITION_H
