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

  LogicalResult verify() { return success(); }

protected:
  explicit OpState(Instruction *state) : state(state) {}

private:
  Instruction *state;
};

namespace OpTrait {
template <typename ConcreteType, template <typename> class TraitType>
class TraitBase {
protected:
  Instruction *getInstruction() {
    return static_cast<ConcreteType *>(this)->getInstruction();
  }
};

template <typename ConcreteType>
class ZeroOperands : public TraitBase<ConcreteType, ZeroOperands> {};

template <typename ConcreteType>
class IsCommutative : public TraitBase<ConcreteType, IsCommutative> {};
} // namespace OpTrait

namespace op_definition_impl {
/// Trait to check if T provides a `verifyTrait` method.
template <typename T, typename... Args>
using has_verify_trait =
    decltype(T::verifyTrait(std::declval<Instruction *>()));
template <typename T>
using detect_has_verify_trait = llvm::is_detected<has_verify_trait, T>;

/// Verify the given trait if it provides a verifier.
template <typename T>
LogicalResult verifyTrait(Instruction *op) {
  if constexpr (detect_has_verify_trait<T>::value)
    return T::verifyTrait(op);
  else
    return success();
}

/// Given a set of traits, return the result of verifying the given operation.
template <typename... Ts>
LogicalResult verifyTraits(Instruction *op) {
  // Avoid instantiating an identical no-op verifier for each absent hook.
  return success(
      (succeeded(verifyTrait<std::conditional_t<
                     detect_has_verify_trait<Ts>::value, Ts, void>>(op)) &&
       ...));
}
} // namespace op_definition_impl

/// Concrete operations supply a name and a set of traits. All instance data
/// belongs to the underlying instruction.
template <typename ConcreteType, template <typename> class... Traits>
class Op : public OpState, public Traits<ConcreteType>... {
public:
  using OpState::getInstruction;
  using ConcreteOpType = ConcreteType;
  Op() : OpState(nullptr) {}
  Op(std::nullptr_t) : OpState(nullptr) {}
  explicit Op(Instruction *inst) : OpState(inst) {}

  static bool classof(Instruction *inst) {
    return inst->getTypeID() == TypeID::get<ConcreteType>();
  }

  static mlir::detail::InterfaceMap getInterfaceMap() {
    return mlir::detail::InterfaceMap::get<Traits<ConcreteType>...>();
  }

  static bool hasTrait(TypeID id) {
    return ((id == TypeID::get<Traits>()) || ...);
  }

  static LogicalResult verifyInvariants(Instruction *inst) {
    static_assert(sizeof(ConcreteType) == sizeof(Instruction *),
                  "operation classes must not have data members");
    return failure(
        failed(
            op_definition_impl::verifyTraits<Traits<ConcreteType>...>(inst)) ||
        failed(cast<ConcreteType>(inst).verify()));
  }

  template <typename... Models>
  static void attachInterface(BIRContext &context) {
    (context.attachInterface<Models, ConcreteType>(), ...);
  }

  template <template <typename> class Trait>
  static constexpr bool hasTrait() {
    return llvm::is_one_of<Trait<ConcreteType>, Traits<ConcreteType>...>::value;
  }
};

/// This class represents the base of an instruction interface. See
/// `mlir::detail::Interface` for requirements on the `Traits` type.
template <typename ConcreteType, typename Traits>
class OpInterface
    : public mlir::detail::Interface<ConcreteType, Instruction *, Traits,
                                     Op<ConcreteType>, OpTrait::TraitBase> {
public:
  using Base = OpInterface<ConcreteType, Traits>;
  using InterfaceBase =
      mlir::detail::Interface<ConcreteType, Instruction *, Traits,
                              Op<ConcreteType>, OpTrait::TraitBase>;

  /// Inherit the base class constructor.
  using InterfaceBase::InterfaceBase;

protected:
  /// Returns the impl interface instance for the given instruction.
  static typename InterfaceBase::Concept *getInterfaceFor(Instruction *op) {
    return getInterfaceFor(op->getName());
  }

  /// A static interface method requires the named instruction to provide a
  /// model.
  static const typename InterfaceBase::Concept *
  getInterfaceForStaticMethod(InstructionName name) {
    auto *model = getInterfaceFor(name);
    assert(model && "expected instruction to implement the interface");
    return model;
  }

  static typename InterfaceBase::Concept *
  getInterfaceFor(InstructionName name) {
    return name.getInterface<ConcreteType>();
  }

  /// Allow access to `getInterfaceFor`.
  friend InterfaceBase;
};
} // namespace bir

#endif // BIR_IR_OPDEFINITION_H
