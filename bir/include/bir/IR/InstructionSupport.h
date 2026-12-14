//===- InstructionSupport.h - Instruction support ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONSUPPORT_H
#define BIR_IR_INSTRUCTIONSUPPORT_H

#include "bir/IR/Value.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"

namespace llvm {
class BitVector;
} // namespace llvm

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

/// Mutable builder state consumed when an instruction is allocated.
struct InstructionState {
  explicit InstructionState(InstructionName name) : name(name) {}

  void addOperands(ArrayRef<OpResult> values) {
    operands.append(values.begin(), values.end());
  }
  void addTypes(ArrayRef<Type> resultTypes) {
    types.append(resultTypes.begin(), resultTypes.end());
  }

  InstructionName name;
  SmallVector<OpResult, 4> operands;
  SmallVector<Type, 2> types;
};

namespace detail {
/// This class handles the management of instruction operands. Operands are
/// stored either in a trailing array, or a dynamically resizable vector.
class alignas(8) OperandStorage {
public:
  OperandStorage(Instruction *owner, OpOperand *trailingOperands,
                 ArrayRef<OpResult> values);
  ~OperandStorage();

  /// Replace the operands contained in the storage with the ones provided in
  /// 'values'.
  void setOperands(Instruction *owner, ArrayRef<OpResult> values);

  /// Replace the operands beginning at 'start' and ending at 'start' + 'length'
  /// with the ones provided in 'operands'. 'operands' may be smaller or larger
  /// than the range pointed to by 'start'+'length'.
  void setOperands(Instruction *owner, unsigned start, unsigned length,
                   ArrayRef<OpResult> operands);

  /// Erase the operands held by the storage within the given range.
  void eraseOperands(unsigned start, unsigned length);

  /// Erase the operands held by the storage that have their corresponding bit
  /// set in `eraseIndices`.
  void eraseOperands(const llvm::BitVector &eraseIndices);

  /// Get the instruction operands held by the storage.
  MutableArrayRef<OpOperand> getOperands() { return {operandStorage, size()}; }

  /// Return the number of operands held in the storage.
  unsigned size() const { return numOperands; }

private:
  /// Resize the storage to the given size. Returns the array containing the new
  /// operands.
  MutableArrayRef<OpOperand> resize(Instruction *owner, size_t newSize);

  /// Includes unused slots available for in-place growth.
  unsigned capacity : 31;
  /// A flag indicating if the operand storage was dynamically allocated, as
  /// opposed to inlined into the owning instruction.
  unsigned isStorageDynamic : 1;
  /// The number of operands within the storage.
  unsigned numOperands;
  /// A pointer to the operand storage.
  OpOperand *operandStorage;
};
} // namespace detail
} // namespace bir

#endif // BIR_IR_INSTRUCTIONSUPPORT_H
