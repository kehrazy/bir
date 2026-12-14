//===- InstructionSupport.h - Instruction support ----------------*- C++
//-*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONSUPPORT_H
#define BIR_IR_INSTRUCTIONSUPPORT_H

#include "bir/IR/Types.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"

namespace bir {
class Instruction;

/// A context-local handle to the traits and interfaces of an instruction kind.
class InstructionName {
public:
  using HasTraitFn = bool (*)(TypeID);
  using InterfaceMap = mlir::detail::InterfaceMap;

  template <typename ConcreteOp>
  static InstructionName get(BIRContext *context) {
    return get(context, TypeID::get<ConcreteOp>(),
               ConcreteOp::getOperationName(), ConcreteOp::getHasTraitFn(),
               &ConcreteOp::getInterfaceMap);
  }

  BIRContext *getContext() const;
  TypeID getTypeID() const;
  StringRef getStringRef() const;

  bool operator==(InstructionName other) const { return impl == other.impl; }
  bool operator!=(InstructionName other) const { return impl != other.impl; }

  bool hasTrait(TypeID id) const;
  template <template <typename> class Trait>
  bool hasTrait() const {
    return hasTrait(TypeID::get<Trait>());
  }

  template <typename Interface>
  typename Interface::Concept *getInterface() const {
    if (auto *slot = getExtensions().lookup<detail::InterfaceSlot<Interface>>())
      return slot->model;
    return getInterfaceMap().lookup<Interface>();
  }

  template <typename Interface>
  bool hasInterface() const {
    return getInterface<Interface>() != nullptr;
  }

private:
  struct Impl;
  explicit InstructionName(Impl *impl) : impl(impl) {}
  static InstructionName get(BIRContext *context, TypeID typeID, StringRef name,
                             HasTraitFn hasTrait,
                             InterfaceMap (*getInterfaces)());
  const InterfaceMap &getInterfaceMap() const;
  const InterfaceMap &getExtensions() const;

  Impl *impl;

  friend class AbstractObject;
};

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

/// Mutable builder state. Final instructions store their types and operands
/// inline and retain no references to these vectors.
struct InstructionState {
  explicit InstructionState(InstructionName name) : name(name) {}

  void addOperands(ArrayRef<Result> values) {
    operands.append(values.begin(), values.end());
  }
  void addTypes(ArrayRef<Type> resultTypes) {
    types.append(resultTypes.begin(), resultTypes.end());
  }

  InstructionName name;
  SmallVector<Result, 4> operands;
  SmallVector<Type, 2> types;
};
} // namespace bir

#endif // BIR_IR_INSTRUCTIONSUPPORT_H
