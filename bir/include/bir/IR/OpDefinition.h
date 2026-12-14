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
/// This class implements `Optional` functionality for ParseResult. We don't
/// directly use Optional here, because it provides an implicit conversion
/// to 'bool' which we want to avoid. This class is used to implement tri-state
/// 'parseOptional' functions that may have a failure mode when parsing that
/// shouldn't be attributed to "not present".
class OptionalParseResult {
public:
  OptionalParseResult() = default;
  OptionalParseResult(LogicalResult result) : impl(result) {}
  OptionalParseResult(ParseResult result) : impl(result) {}
  OptionalParseResult(const InFlightDiagnostic &)
      : OptionalParseResult(failure()) {}
  OptionalParseResult(std::nullopt_t) : impl(std::nullopt) {}

  /// Returns true if we contain a valid ParseResult value.
  bool has_value() const { return impl.has_value(); }

  /// Access the internal ParseResult value.
  ParseResult value() const { return *impl; }
  ParseResult operator*() const { return value(); }

private:
  std::optional<ParseResult> impl;
};

/// Default storage for operations without properties.
struct EmptyProperties {
  bool operator==(const EmptyProperties &) const { return true; }
  bool operator!=(const EmptyProperties &) const { return false; }
};

/// Traits to detect whether an operation defines a `Properties` type, otherwise
/// it'll default to `EmptyProperties`.
template <class Op, class = void>
struct PropertiesSelector {
  using type = EmptyProperties;
};
template <class Op>
struct PropertiesSelector<Op, std::void_t<typename Op::Properties>> {
  using type = typename Op::Properties;
};

/// Common pointer semantics of typed instructions and their interfaces.
class OpState {
public:
  explicit operator bool() const { return state != nullptr; }
  operator Instruction *() const { return state; }
  Instruction *operator->() const { return state; }
  Instruction *getInstruction() const { return state; }
  BIRContext *getContext() const { return state->getContext(); }
  Location getLoc() const { return state->getLoc(); }

  void print(raw_ostream &os, OpPrintingFlags flags = {}) {
    state->print(os, flags);
  }
  LLVM_DUMP_METHOD void dump() { state->dump(); }
  LLVM_DUMP_METHOD void dumpPretty() { state->dumpPretty(); }
  void printProperties(OpAsmPrinter &) {}
  LogicalResult setPropertiesFromAttr(DictionaryAttr) {
    return emitOpError("cannot read properties from a dictionary");
  }

  InFlightDiagnostic emitError(const Twine &message = {});
  InFlightDiagnostic emitOpError(const Twine &message = {});
  InFlightDiagnostic emitWarning(const Twine &message = {});
  InFlightDiagnostic emitRemark(const Twine &message = {});
  InFlightDiagnostic emitNote(const Twine &message = {});

  LogicalResult verify() { return success(); }

protected:
  explicit OpState(Instruction *state) : state(state) {}

  static EmptyProperties &getEmptyProperties() {
    static EmptyProperties emptyProperties;
    return emptyProperties;
  }

private:
  Instruction *state;
};

inline raw_ostream &operator<<(raw_ostream &os, OpState op) {
  op.print(os);
  return os;
}

namespace OpTrait {
namespace impl {
LogicalResult verifyValueSizeAttr(Instruction *op, StringRef attrName,
                                  StringRef valueGroupName,
                                  size_t expectedCount,
                                  ArrayRef<int32_t> sizes);
LogicalResult verifyZeroOperands(Instruction *op);
LogicalResult verifyOneOperand(Instruction *op);
LogicalResult verifyNOperands(Instruction *op, unsigned numOperands);
LogicalResult verifyAtLeastNOperands(Instruction *op, unsigned numOperands);
LogicalResult verifySameTypeOperands(Instruction *op);
LogicalResult verifyZeroResults(Instruction *op);
LogicalResult verifyOneResult(Instruction *op);
LogicalResult verifyNResults(Instruction *op, unsigned numResults);
LogicalResult verifyAtLeastNResults(Instruction *op, unsigned numResults);
LogicalResult verifySameOperandsAndResultType(Instruction *op,
                                              unsigned numOperands);
} // namespace impl

template <typename ConcreteType, template <typename> class TraitType>
class TraitBase {
protected:
  Instruction *getInstruction() const {
    return static_cast<const ConcreteType *>(this)->getInstruction();
  }
};

//===----------------------------------------------------------------------===//
// Operand Traits
//===----------------------------------------------------------------------===//

namespace detail {
template <typename ConcreteType, template <typename> class TraitType>
struct MultiOperandTraitBase : public TraitBase<ConcreteType, TraitType> {
  using operand_iterator = Instruction::operand_iterator;
  using operand_range = Instruction::operand_range;

  unsigned getNumOperands() { return this->getInstruction()->getNumOperands(); }

  Value getOperand(unsigned i) { return this->getInstruction()->getOperand(i); }

  void setOperand(unsigned i, Value value) {
    this->getInstruction()->setOperand(i, value);
  }

  operand_iterator operand_begin() {
    return this->getInstruction()->operand_begin();
  }
  operand_iterator operand_end() {
    return this->getInstruction()->operand_end();
  }
  operand_range getOperands() { return this->getInstruction()->getOperands(); }

  auto getOperandTypes() { return this->getInstruction()->getOperandTypes(); }
};
} // namespace detail

/// Place generated constraints after structural checks and before custom
/// traits.
template <typename ConcreteType>
class OpInvariants : public TraitBase<ConcreteType, OpInvariants> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    return cast<ConcreteType>(op).verifyInvariantsImpl();
  }
};

template <typename ConcreteType>
class AttrSizedOperandSegments
    : public TraitBase<ConcreteType, AttrSizedOperandSegments> {
public:
  static StringRef getOperandSegmentSizeAttr() { return "operandSegmentSizes"; }

  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyValueSizeAttr(
        op, getOperandSegmentSizeAttr(), "operand", op->getNumOperands(),
        cast<ConcreteType>(op).getProperties().operandSegmentSizes);
  }
};

/// Similar to AttrSizedOperandSegments but used for results.
template <typename ConcreteType>
class AttrSizedResultSegments
    : public TraitBase<ConcreteType, AttrSizedResultSegments> {
public:
  static StringRef getResultSegmentSizeAttr() { return "resultSegmentSizes"; }

  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyValueSizeAttr(
        op, getResultSegmentSizeAttr(), "result", op->getNumResults(),
        cast<ConcreteType>(op).getProperties().resultSegmentSizes);
  }
};

template <typename ConcreteType>
class IsTerminator : public TraitBase<ConcreteType, IsTerminator> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    if (op->getBlock() && &op->getBlock()->back() != op)
      return op->emitOpError("must be the last instruction in its block");
    return success();
  }
};

template <typename ConcreteType>
class ZeroOperands : public TraitBase<ConcreteType, ZeroOperands> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyZeroOperands(op);
  }
};

template <typename ConcreteType>
class OneOperand : public TraitBase<ConcreteType, OneOperand> {
public:
  Value getOperand() { return this->getInstruction()->getOperand(0); }

  void setOperand(Value value) { this->getInstruction()->setOperand(0, value); }

  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyOneOperand(op);
  }
};

template <unsigned N>
class NOperands {
public:
  static_assert(N > 1, "use ZeroOperands/OneOperand for N < 2");

  template <typename ConcreteType>
  class Impl
      : public detail::MultiOperandTraitBase<ConcreteType, NOperands<N>::Impl> {
  public:
    static LogicalResult verifyTrait(Instruction *op) {
      return impl::verifyNOperands(op, N);
    }
  };
};

template <unsigned N>
class AtLeastNOperands {
public:
  template <typename ConcreteType>
  class Impl : public detail::MultiOperandTraitBase<ConcreteType,
                                                    AtLeastNOperands<N>::Impl> {
  public:
    static LogicalResult verifyTrait(Instruction *op) {
      return impl::verifyAtLeastNOperands(op, N);
    }
  };
};

template <typename ConcreteType>
class VariadicOperands
    : public detail::MultiOperandTraitBase<ConcreteType, VariadicOperands> {};

//===----------------------------------------------------------------------===//
// Result Traits
//===----------------------------------------------------------------------===//

template <typename ConcreteType>
class ZeroResults : public TraitBase<ConcreteType, ZeroResults> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyZeroResults(op);
  }
};

namespace detail {
template <typename ConcreteType, template <typename> class TraitType>
struct MultiResultTraitBase : public TraitBase<ConcreteType, TraitType> {
  using result_iterator = Instruction::result_iterator;
  using result_range = Instruction::result_range;

  unsigned getNumResults() { return this->getInstruction()->getNumResults(); }

  OpResult getResult(unsigned i) {
    return this->getInstruction()->getResult(i);
  }

  Type getType(unsigned i) { return getResult(i).getType(); }

  result_iterator result_begin() {
    return this->getInstruction()->result_begin();
  }
  result_iterator result_end() { return this->getInstruction()->result_end(); }
  result_range getResults() { return this->getInstruction()->getResults(); }

  auto getResultTypes() { return this->getInstruction()->getResultTypes(); }
};
} // namespace detail

template <typename ConcreteType>
class OneResult : public TraitBase<ConcreteType, OneResult> {
public:
  void replaceAllUsesWith(Value newValue) {
    this->getInstruction()->getResult(0).replaceAllUsesWith(newValue);
  }

  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifyOneResult(op);
  }
};

/// Expose a single result as a statically typed slot.
template <typename ResultType>
class OneTypedResult {
public:
  template <typename ConcreteType>
  class Impl
      : public TraitBase<ConcreteType, OneTypedResult<ResultType>::Impl> {
  public:
    TypedValue<ResultType> getResult() const {
      return cast<TypedValue<ResultType>>(this->getInstruction()->getResult(0));
    }

    operator TypedValue<ResultType>() const { return getResult(); }

    ResultType getType() const { return getResult().getType(); }
  };
};

template <unsigned N>
class NResults {
public:
  static_assert(N > 1, "use ZeroResults/OneResult for N < 2");

  template <typename ConcreteType>
  class Impl
      : public detail::MultiResultTraitBase<ConcreteType, NResults<N>::Impl> {
  public:
    static LogicalResult verifyTrait(Instruction *op) {
      return impl::verifyNResults(op, N);
    }
  };
};

template <unsigned N>
class AtLeastNResults {
public:
  template <typename ConcreteType>
  class Impl : public detail::MultiResultTraitBase<ConcreteType,
                                                   AtLeastNResults<N>::Impl> {
  public:
    static LogicalResult verifyTrait(Instruction *op) {
      return impl::verifyAtLeastNResults(op, N);
    }
  };
};

template <typename ConcreteType>
class VariadicResults
    : public detail::MultiResultTraitBase<ConcreteType, VariadicResults> {};

//===----------------------------------------------------------------------===//
// Other Traits
//===----------------------------------------------------------------------===//

template <typename ConcreteType>
class SameTypeOperands : public TraitBase<ConcreteType, SameTypeOperands> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    return impl::verifySameTypeOperands(op);
  }
};

template <typename ConcreteType>
class SameOperandsAndResultType
    : public TraitBase<ConcreteType, SameOperandsAndResultType> {
public:
  static LogicalResult verifyTrait(Instruction *inst) {
    return impl::verifySameOperandsAndResultType(inst, inst->getNumOperands());
  }
};

template <typename ConcreteType>
class ConstantLike : public TraitBase<ConcreteType, ConstantLike> {
public:
  static LogicalResult verifyTrait(Instruction *op) {
    static_assert(ConcreteType::template hasTrait<OneResult>(),
                  "expected operation to produce one result");
    static_assert(ConcreteType::template hasTrait<ZeroOperands>(),
                  "expected operation to take zero operands");
    return success();
  }
};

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

  ConcreteType clone() { return cast<ConcreteType>(getInstruction()->clone()); }

  static constexpr bool hasProperties() {
    return !std::is_same_v<
        typename ConcreteType::template InferredProperties<ConcreteType>,
        EmptyProperties>;
  }

  template <typename T>
  using InferredProperties = typename PropertiesSelector<T>::type;
  template <typename T = ConcreteType>
  InferredProperties<T> &getProperties() {
    if constexpr (!hasProperties())
      return getEmptyProperties();
    return *getInstruction()
                ->getPropertiesStorage()
                .template as<InferredProperties<T> *>();
  }

  template <typename T = ConcreteType>
  const InferredProperties<T> &getProperties() const {
    return const_cast<Op *>(this)->template getProperties<T>();
  }

  /// This hook populates defaults for unset properties.
  template <typename T = ConcreteType>
  static void populateDefaultProperties(InstructionName opName,
                                        InferredProperties<T> &properties) {}

  /// Hash the provided properties. This default implementation forwards to a
  /// free function `computeHash` that can be looked up with ADL in the
  /// namespace where the properties are defined. It can also be overridden in
  /// the derived ConcreteOp.
  template <typename PropertiesTy>
  static llvm::hash_code computePropertiesHash(const PropertiesTy &prop) {
    return computeHash(prop);
  }

  static bool classof(Instruction *inst) {
    return inst->getTypeID() == TypeID::get<ConcreteType>();
  }

  template <typename T>
  using has_populate_default_attrs = decltype(&T::populateDefaultAttrs);

  static constexpr InstructionName::PopulateDefaultAttrsFn
  getPopulateDefaultAttrsFn() {
    if constexpr (llvm::is_detected<has_populate_default_attrs,
                                    ConcreteType>::value)
      return &ConcreteType::populateDefaultAttrs;
    return nullptr;
  }

  template <typename T>
  using has_parse = decltype(T::parse(std::declval<OpAsmParser &>(),
                                      std::declval<InstructionState &>()));

  static constexpr InstructionName::ParseAssemblyFn getParseAssemblyFn() {
    if constexpr (llvm::is_detected<has_parse, ConcreteType>::value)
      return &ConcreteType::parse;
    return nullptr;
  }

  template <typename T>
  using has_print =
      decltype(std::declval<T>().print(std::declval<OpAsmPrinter &>()));

  static constexpr InstructionName::PrintAssemblyFn getPrintAssemblyFn() {
    if constexpr (llvm::is_detected<has_print, ConcreteType>::value)
      return [](Instruction *op, OpAsmPrinter &printer) {
        cast<ConcreteType>(op).print(printer);
      };
    return nullptr;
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

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::EmptyProperties)

#endif // BIR_IR_OPDEFINITION_H
