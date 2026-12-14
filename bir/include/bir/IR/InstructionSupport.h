//===- InstructionSupport.h - Instruction support ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONSUPPORT_H
#define BIR_IR_INSTRUCTIONSUPPORT_H

#include "bir/IR/Location.h"
#include "bir/IR/ValueRange.h"
#include "llvm/ADT/Hashing.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"

namespace llvm {
class BitVector;
} // namespace llvm

namespace bir {
class Instruction;
struct EmptyProperties;

//===----------------------------------------------------------------------===//
// PropertyRef
//===----------------------------------------------------------------------===//

/// Type-safe wrapper around a void* for passing properties, including the
/// properties structs of operations, generically through APIs. Pairs data with
/// a TypeID for assert-based type checking. Note that the type in the type ID
/// is the **storage** type of the property, and that the default object has a
/// null data pointer and a type ID equal to the type ID for `void`.
class PropertyRef {
public:
  PropertyRef() = default;
  PropertyRef(TypeID typeID, void *data) : typeID(typeID), data(data) {}
  operator bool() const { return data != nullptr; }
  template <typename Dest>
  Dest as() const {
    static_assert(std::is_pointer_v<Dest>,
                  "PropertyRef::as<T>() requires T to be a pointer type");
    assert((typeID ==
            TypeID::get<std::remove_cv_t<std::remove_pointer_t<Dest>>>()) &&
           "Property type mismatch: TypeID does not match requested type");
    return static_cast<Dest>(data);
  }
  TypeID getTypeID() const { return typeID; }

private:
  TypeID typeID;
  void *data = nullptr;
};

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

  int getOpPropertyByteSize() const { return impl->getOpPropertyByteSize(); }

  TypeID getOpPropertiesTypeID() const { return impl->propertiesTypeID; }
  void destroyOpProperties(PropertyRef properties) const {
    impl->deleteProperties(properties);
  }
  void initOpProperties(PropertyRef storage, PropertyRef init) const {
    impl->initProperties(*this, storage, init);
  }
  void copyOpProperties(PropertyRef lhs, PropertyRef rhs) const {
    return impl->copyProperties(lhs, rhs);
  }

  bool compareOpProperties(PropertyRef lhs, PropertyRef rhs) const {
    return impl->compareProperties(lhs, rhs);
  }

  llvm::hash_code hashOpProperties(PropertyRef properties) const {
    return impl->hashProperties(properties);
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

    virtual int getOpPropertyByteSize() = 0;
    virtual void initProperties(InstructionName name, PropertyRef storage,
                                PropertyRef init) = 0;
    virtual void deleteProperties(PropertyRef) = 0;
    virtual void copyProperties(PropertyRef, PropertyRef) = 0;
    virtual bool compareProperties(PropertyRef, PropertyRef) = 0;
    virtual llvm::hash_code hashProperties(PropertyRef) = 0;

    TypeID propertiesTypeID;
    AbstractObject &object;
    StringRef name;
    InterfaceMap interfaceMap;
  };

  template <typename ConcreteOp>
  struct Model final : Impl {
    using Properties = std::remove_reference_t<
        decltype(std::declval<ConcreteOp>().getProperties())>;
    explicit Model(AbstractObject &object)
        : Impl(object, ConcreteOp::getOperationName(),
               ConcreteOp::getInterfaceMap()) {
      propertiesTypeID = TypeID::get<Properties>();
    }
    bool hasTrait(TypeID id) const final { return ConcreteOp::hasTrait(id); }
    LogicalResult verifyInvariants(Instruction *inst) const final {
      return ConcreteOp::verifyInvariants(inst);
    }
    static constexpr bool hasProperties = ConcreteOp::hasProperties();
    int getOpPropertyByteSize() final {
      if constexpr (hasProperties)
        return sizeof(Properties);
      return 0;
    }
    void initProperties(InstructionName opName, PropertyRef storage,
                        PropertyRef init) final {
      if (init)
        new (storage.as<Properties *>()) Properties(*init.as<Properties *>());
      else
        new (storage.as<Properties *>()) Properties();
      if constexpr (hasProperties)
        ConcreteOp::populateDefaultProperties(opName,
                                              *storage.as<Properties *>());
    }
    void deleteProperties(PropertyRef prop) final {
      prop.as<Properties *>()->~Properties();
    }
    bool compareProperties(PropertyRef lhs, PropertyRef rhs) final {
      if constexpr (hasProperties)
        return *lhs.as<Properties *>() == *rhs.as<Properties *>();
      return true;
    }
    void copyProperties(PropertyRef lhs, PropertyRef rhs) final {
      if constexpr (hasProperties)
        *lhs.as<Properties *>() = *rhs.as<Properties *>();
    }
    llvm::hash_code hashProperties(PropertyRef prop) final {
      if constexpr (hasProperties)
        return ConcreteOp::computePropertiesHash(*prop.as<Properties *>());

      return {};
    }
    static_assert(alignof(Properties) <= 8 && sizeof(Properties) <= 8 * 255,
                  "properties must fit in the instruction's inline storage");
  };

  struct UnregisteredOpModel final : Impl {
    using Impl::Impl;
    int getOpPropertyByteSize() final { return 0; }
    void initProperties(InstructionName, PropertyRef, PropertyRef) final {}
    void deleteProperties(PropertyRef) final {}
    void copyProperties(PropertyRef, PropertyRef) final {}
    bool compareProperties(PropertyRef, PropertyRef) final { return true; }
    llvm::hash_code hashProperties(PropertyRef) final { return {}; }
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
  explicit InstructionState(InstructionName name)
      : InstructionState(UnknownLoc::get(name.getContext()), name) {}
  InstructionState(Location location, StringRef name)
      : InstructionState(location,
                         InstructionName(name, location.getContext())) {}
  InstructionState(Location location, InstructionName name)
      : location(location), name(name) {}
  InstructionState(InstructionName name, ValueRange operands,
                   ArrayRef<Type> types = {})
      : InstructionState(name) {
    addOperands(operands);
    addTypes(types);
  }

  InstructionState(InstructionState &&other);
  InstructionState &operator=(InstructionState &&other);
  InstructionState(const InstructionState &) = delete;
  InstructionState &operator=(const InstructionState &) = delete;
  ~InstructionState();

  /// Return the properties to copy into the instruction on creation.
  template <typename T>
  T &getOrAddProperties() {
    if (!properties) {
      properties = PropertyRef(TypeID::get<T>(), new T{});
      propertiesDeleter = [](PropertyRef prop) { delete prop.as<const T *>(); };
    }
    return *properties.as<T *>();
  }
  PropertyRef getRawProperties() const { return properties; }

  /// Borrow the caller's properties until the instruction is created.
  template <typename T>
  void useProperties(T &newProperties) {
    assert(!properties && "properties already provided");
    properties = PropertyRef(TypeID::get<T>(), &newProperties);
  }

  void addOperands(ValueRange values) {
    operands.append(values.begin(), values.end());
  }
  void addTypes(ArrayRef<Type> resultTypes) {
    types.append(resultTypes.begin(), resultTypes.end());
  }

  Location location;
  InstructionName name;
  SmallVector<Value, 4> operands;
  SmallVector<Type, 2> types;

private:
  PropertyRef properties;
  void (*propertiesDeleter)(PropertyRef) = nullptr;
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
