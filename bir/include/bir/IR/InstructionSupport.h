//===- InstructionSupport.h - Instruction support ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONSUPPORT_H
#define BIR_IR_INSTRUCTIONSUPPORT_H

#include "bir/IR/ValueRange.h"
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
  using InterfaceMap = mlir::detail::InterfaceMap;

  InstructionName(StringRef name, BIRContext *context);

  template <typename ConcreteOp>
  static InstructionName get(BIRContext *context) {
    auto *object =
        context->getOrCreateAbstractObject(TypeID::get<ConcreteOp>());
    auto *&impl = getImpl(*object);
    if (!impl) {
      impl = context->create<Model<ConcreteOp>>(*object);
      registerOperation(context, impl);
    }
    return InstructionName(impl);
  }

  BIRContext *getContext() const;
  TypeID getTypeID() const;
  StringRef getStringRef() const;

  bool isRegistered() const { return getTypeID() != TypeID::get<void>(); }

  bool operator==(InstructionName other) const { return impl == other.impl; }
  bool operator!=(InstructionName other) const { return impl != other.impl; }

  LogicalResult verifyInvariants(Instruction *inst) const {
    return impl->verifyInvariants(inst);
  }

  bool hasTrait(TypeID id) const { return impl->hasTrait(id); }
  template <template <typename> class Trait>
  bool hasTrait() const {
    return hasTrait(TypeID::get<Trait>());
  }

  template <typename Interface>
  typename Interface::Concept *getInterface() const {
    if (auto *slot = getExtensions().lookup<detail::InterfaceSlot<Interface>>())
      return slot->model;
    return impl->interfaceMap.lookup<Interface>();
  }

  template <typename Interface>
  bool hasInterface() const {
    return getInterface<Interface>() != nullptr;
  }

private:
  /// Type-erased hooks shared by all instances of a registered operation.
  struct Impl {
    Impl(AbstractObject &object, StringRef name, InterfaceMap interfaces)
        : object(object), name(name), interfaceMap(std::move(interfaces)) {}
    virtual ~Impl() = default;
    virtual bool hasTrait(TypeID id) const = 0;
    virtual LogicalResult verifyInvariants(Instruction *inst) const = 0;

    AbstractObject &object;
    StringRef name;
    InterfaceMap interfaceMap;
  };

  template <typename ConcreteOp>
  struct Model final : Impl {
    explicit Model(AbstractObject &object)
        : Impl(object, ConcreteOp::getOperationName(),
               ConcreteOp::getInterfaceMap()) {}
    bool hasTrait(TypeID id) const final { return ConcreteOp::hasTrait(id); }
    LogicalResult verifyInvariants(Instruction *inst) const final {
      return ConcreteOp::verifyInvariants(inst);
    }
  };

  struct UnregisteredOpModel final : Impl {
    using Impl::Impl;
    bool hasTrait(TypeID) const final { return false; }
    LogicalResult verifyInvariants(Instruction *) const final {
      return success();
    }
  };

  static void registerOperation(BIRContext *context, Impl *impl);
  explicit InstructionName(Impl *impl) : impl(impl) {}
  static Impl *&getImpl(AbstractObject &object);
  const InterfaceMap &getExtensions() const;

  Impl *impl;

  friend class AbstractObject;
  friend class BIRContextImpl;
};

/// Mutable builder state consumed when an instruction is allocated.
struct InstructionState {
  explicit InstructionState(InstructionName name) : name(name) {}
  InstructionState(InstructionName name, ValueRange operands,
                   ArrayRef<Type> types = {})
      : name(name) {
    addOperands(operands);
    addTypes(types);
  }

  void addOperands(ValueRange values) {
    operands.append(values.begin(), values.end());
  }
  void addTypes(ArrayRef<Type> resultTypes) {
    types.append(resultTypes.begin(), resultTypes.end());
  }

  InstructionName name;
  SmallVector<Value, 4> operands;
  SmallVector<Type, 2> types;
};

namespace detail {
/// This class handles the management of instruction operands. Operands are
/// stored either in a trailing array, or a dynamically resizable vector.
class alignas(8) OperandStorage {
public:
  OperandStorage(Instruction *owner, OpOperand *trailingOperands,
                 ValueRange values);
  ~OperandStorage();

  /// Replace the operands contained in the storage with the ones provided in
  /// 'values'.
  void setOperands(Instruction *owner, ValueRange values);

  /// Replace the operands beginning at 'start' and ending at 'start' + 'length'
  /// with the ones provided in 'operands'. 'operands' may be smaller or larger
  /// than the range pointed to by 'start'+'length'.
  void setOperands(Instruction *owner, unsigned start, unsigned length,
                   ValueRange operands);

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
