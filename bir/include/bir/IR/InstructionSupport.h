//===- InstructionSupport.h - Instruction support ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTIONSUPPORT_H
#define BIR_IR_INSTRUCTIONSUPPORT_H

#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Location.h"
#include "bir/IR/Region.h"
#include "bir/IR/ValueRange.h"
#include "llvm/ADT/Hashing.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include <optional>

namespace llvm {
class BitVector;
} // namespace llvm

namespace bir {
class Instruction;
class NamedAttrList;
class OpAsmParser;
class OpAsmPrinter;
struct InstructionState;

class OpPrintingFlags {
public:
  OpPrintingFlags &printGenericOpForm(bool enable = true) {
    printGeneric = enable;
    return *this;
  }
  /// Allow compact expression syntax that omits type and layout information.
  OpPrintingFlags &printPretty(bool enable = true) {
    pretty = enable;
    return *this;
  }
  OpPrintingFlags &assumeVerified(bool enable = true) {
    verified = enable;
    return *this;
  }
  OpPrintingFlags &printInputTypes(bool enable = true) {
    inputTypes = enable;
    return *this;
  }
  OpPrintingFlags &enableDebugInfo(bool enable = true) {
    debugInfo = enable;
    return *this;
  }

  bool shouldPrintGenericOpForm() const { return printGeneric; }
  bool shouldPrintPretty() const { return pretty; }
  bool shouldAssumeVerified() const { return verified; }
  bool shouldPrintInputTypes() const { return inputTypes; }
  bool shouldPrintDebugInfo() const { return debugInfo; }

private:
  bool printGeneric = false;
  bool pretty = false;
  bool verified = false;
  bool debugInfo = false;
  bool inputTypes = false;
};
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

  /// Look up a registered instruction without creating an unregistered name.
  static std::optional<InstructionName> lookup(StringRef name,
                                               BIRContext *context);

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

  const void *getAsOpaquePointer() const { return impl; }
  static InstructionName getFromOpaquePointer(const void *p) {
    return InstructionName(static_cast<Impl *>(const_cast<void *>(p)));
  }
  bool hasInterface(TypeID id) const {
    return impl->interfaceMap.contains(id) || getExtensions().contains(id);
  }

  bool isRegistered() const { return getTypeID() != TypeID::get<void>(); }

  bool operator==(InstructionName other) const { return impl == other.impl; }
  bool operator!=(InstructionName other) const { return impl != other.impl; }

  LogicalResult verifyInvariants(Instruction *inst) const {
    return impl->verifyInvariants(inst);
  }

  using PopulateDefaultAttrsFn = void (*)(InstructionName, NamedAttrList &);
  PopulateDefaultAttrsFn getPopulateDefaultAttrsFn() const {
    return impl->populateDefaultAttrs;
  }

  using ParseAssemblyFn = ParseResult (*)(OpAsmParser &, InstructionState &);
  ParseAssemblyFn getParseAssemblyFn() const { return impl->parseAssembly; }

  using PrintAssemblyFn = void (*)(Instruction *, OpAsmPrinter &, StringRef);
  PrintAssemblyFn getPrintAssemblyFn() const { return impl->printAssembly; }
  void printProperties(Instruction *op, OpAsmPrinter &printer) const {
    impl->printProperties(op, printer);
  }

  LogicalResult setPropertiesFromAttr(Instruction *op,
                                      DictionaryAttr attr) const {
    return impl->setPropertiesFromAttr(op, attr);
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

  template <template <typename> class Trait>
  bool mightHaveTrait() const {
    return !isRegistered() || hasTrait<Trait>();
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

    PopulateDefaultAttrsFn populateDefaultAttrs = nullptr;
    ParseAssemblyFn parseAssembly = nullptr;
    PrintAssemblyFn printAssembly = nullptr;
    virtual void printProperties(Instruction *, OpAsmPrinter &) const {}
    virtual LogicalResult setPropertiesFromAttr(Instruction *,
                                                DictionaryAttr) const;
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
      populateDefaultAttrs = ConcreteOp::getPopulateDefaultAttrsFn();
      parseAssembly = ConcreteOp::getParseAssemblyFn();
      printAssembly = ConcreteOp::getPrintAssemblyFn();
      propertiesTypeID = TypeID::get<Properties>();
    }
    bool hasTrait(TypeID id) const final { return ConcreteOp::hasTrait(id); }
    LogicalResult verifyInvariants(Instruction *inst) const final {
      return ConcreteOp::verifyInvariants(inst);
    }
    void printProperties(Instruction *inst, OpAsmPrinter &printer) const final {
      if constexpr (hasProperties)
        cast<ConcreteOp>(inst).printProperties(printer);
    }
    LogicalResult setPropertiesFromAttr(Instruction *inst,
                                        DictionaryAttr attr) const final {
      if constexpr (hasProperties)
        return cast<ConcreteOp>(inst).setPropertiesFromAttr(attr);
      return Impl::setPropertiesFromAttr(inst, attr);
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

//===----------------------------------------------------------------------===//
// Attribute Dictionary-Like Interface
//===----------------------------------------------------------------------===//

/// Attribute collections provide a dictionary-like interface. Define common
/// lookup functions.
namespace impl {
/// Unsorted string search or identifier lookups are linear scans.
template <typename IteratorT, typename NameT>
std::pair<IteratorT, bool> findAttrUnsorted(IteratorT first, IteratorT last,
                                            NameT name) {
  for (auto it = first; it != last; ++it)
    if (it->getName() == name)
      return {it, true};
  return {last, false};
}

/// Using llvm::lower_bound requires an extra string comparison to check whether
/// the returned iterator points to the found element or whether it indicates
/// the lower bound. Skip this redundant comparison by checking if `compare ==
/// 0` during the binary search.
template <typename IteratorT>
std::pair<IteratorT, bool> findAttrSorted(IteratorT first, IteratorT last,
                                          StringRef name) {
  ptrdiff_t length = std::distance(first, last);

  while (length > 0) {
    ptrdiff_t half = length / 2;
    IteratorT mid = first + half;
    int compare = mid->getName().getValue().compare(name);
    if (compare < 0) {
      first = mid + 1;
      length = length - half - 1;
    } else if (compare > 0) {
      length = half;
    } else {
      return {mid, true};
    }
  }
  return {first, false};
}

/// StringAttr lookups on large attribute lists will switch to string binary
/// search. String binary searches become significantly faster than linear scans
/// with the identifier when the attribute list becomes very large.
template <typename IteratorT>
std::pair<IteratorT, bool> findAttrSorted(IteratorT first, IteratorT last,
                                          StringAttr name) {
  constexpr size_t kSmallAttributeList = 16;
  if (static_cast<size_t>(std::distance(first, last)) > kSmallAttributeList)
    return findAttrSorted(first, last, name.getValue());
  return findAttrUnsorted(first, last, name);
}
} // namespace impl

//===----------------------------------------------------------------------===//
// NamedAttrList
//===----------------------------------------------------------------------===//

/// NamedAttrList is an array of NamedAttributes that tracks whether it is
/// sorted and does some basic work to remain sorted.
class NamedAttrList {
public:
  using iterator = llvm::SmallVectorImpl<NamedAttribute>::iterator;
  using const_iterator = llvm::SmallVectorImpl<NamedAttribute>::const_iterator;
  using reference = NamedAttribute &;
  using const_reference = const NamedAttribute &;
  using size_type = size_t;

  NamedAttrList() : dictionarySorted({}, true) {}
  NamedAttrList(ArrayRef<NamedAttribute> attributes);
  NamedAttrList(DictionaryAttr attributes);
  NamedAttrList(const_iterator inStart, const_iterator inEnd);

  template <typename Container>
  NamedAttrList(const Container &vec)
      : NamedAttrList(ArrayRef<NamedAttribute>(vec)) {}

  bool operator!=(const NamedAttrList &other) const {
    return !(*this == other);
  }
  bool operator==(const NamedAttrList &other) const {
    return attrs == other.attrs;
  }

  /// Add an attribute with the specified name.
  void append(StringRef name, Attribute attr) {
    append(NamedAttribute(name, attr));
  }

  /// Add an attribute with the specified name.
  void append(StringAttr name, Attribute attr) {
    append(NamedAttribute(name, attr));
  }

  /// Append the given named attribute.
  void append(NamedAttribute attr) { push_back(attr); }

  /// Add an array of named attributes.
  template <typename RangeT>
  void append(RangeT &&newAttributes) {
    append(std::begin(newAttributes), std::end(newAttributes));
  }

  /// Add a range of named attributes.
  template <typename IteratorT,
            typename = std::enable_if_t<std::is_convertible<
                typename std::iterator_traits<IteratorT>::iterator_category,
                std::input_iterator_tag>::value>>
  void append(IteratorT inStart, IteratorT inEnd) {
    // TODO: expand to handle case where values appended are in order & after
    // end of current list.
    dictionarySorted.setPointerAndInt(nullptr, false);
    attrs.append(inStart, inEnd);
  }

  /// Replaces the attributes with new list of attributes.
  void assign(const_iterator inStart, const_iterator inEnd);

  /// Replaces the attributes with new list of attributes.
  void assign(ArrayRef<NamedAttribute> range) {
    assign(range.begin(), range.end());
  }

  void clear() {
    attrs.clear();
    dictionarySorted.setPointerAndInt(nullptr, false);
  }

  bool empty() const { return attrs.empty(); }

  void reserve(size_type N) { attrs.reserve(N); }

  /// Add an attribute with the specified name.
  void push_back(NamedAttribute newAttribute);

  /// Pop last element from list.
  void pop_back() {
    attrs.pop_back();
    dictionarySorted.setPointer(nullptr);
  }

  /// Returns an entry with a duplicate name the list, if it exists, else
  /// returns std::nullopt.
  std::optional<NamedAttribute> findDuplicate() const;

  /// Return a dictionary attribute for the underlying dictionary. This will
  /// return an empty dictionary attribute if empty rather than null.
  DictionaryAttr getDictionary(BIRContext *context) const;

  /// Return all of the attributes on this operation.
  ArrayRef<NamedAttribute> getAttrs() const;

  /// Return the specified attribute if present, null otherwise.
  Attribute get(StringAttr name) const;
  Attribute get(StringRef name) const;

  /// Return the specified named attribute if present, std::nullopt otherwise.
  std::optional<NamedAttribute> getNamed(StringRef name) const;
  std::optional<NamedAttribute> getNamed(StringAttr name) const;

  /// If the an attribute exists with the specified name, change it to the new
  /// value. Otherwise, add a new attribute with the specified name/value.
  /// Returns the previous attribute value of `name`, or null if no
  /// attribute previously existed with `name`.
  Attribute set(StringAttr name, Attribute value);
  Attribute set(StringRef name, Attribute value);

  /// Erase the attribute with the given name from the list. Return the
  /// attribute that was erased, or nullptr if there was no attribute with such
  /// name.
  Attribute erase(StringAttr name);
  Attribute erase(StringRef name);

  iterator begin() { return attrs.begin(); }
  iterator end() { return attrs.end(); }
  const_iterator begin() const { return attrs.begin(); }
  const_iterator end() const { return attrs.end(); }

  NamedAttrList &operator=(const llvm::SmallVectorImpl<NamedAttribute> &rhs);
  operator ArrayRef<NamedAttribute>() const;

private:
  /// Return whether the attributes are sorted.
  bool isSorted() const { return dictionarySorted.getInt(); }

  /// Erase the attribute at the given iterator position.
  Attribute eraseImpl(llvm::SmallVectorImpl<NamedAttribute>::iterator it);

  /// Lookup an attribute in the list.
  template <typename AttrListT, typename NameT>
  static auto findAttr(AttrListT &attrs, NameT name) {
    return attrs.isSorted()
               ? impl::findAttrSorted(attrs.begin(), attrs.end(), name)
               : impl::findAttrUnsorted(attrs.begin(), attrs.end(), name);
  }

  // These are marked mutable as they may be modified (e.g., sorted)
  mutable SmallVector<NamedAttribute, 4> attrs;
  // Pair with cached DictionaryAttr and status of whether attrs is sorted.
  // Note: just because sorted does not mean a DictionaryAttr has been created
  // but the case where there is a DictionaryAttr but attrs isn't sorted should
  // not occur.
  mutable llvm::PointerIntPair<Attribute, 1, bool> dictionarySorted;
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

  void addAttribute(StringRef name, Attribute attr) {
    attributes.append(name, attr);
  }
  void addAttribute(StringAttr name, Attribute attr) {
    attributes.append(name, attr);
  }
  void addAttributes(ArrayRef<NamedAttribute> attrs) {
    attributes.append(attrs);
  }
  void addOperands(ValueRange values) {
    operands.append(values.begin(), values.end());
  }
  void addTypes(ArrayRef<Type> resultTypes) {
    types.append(resultTypes.begin(), resultTypes.end());
  }

  void addSuccessors(BlockRange blocks) {
    successors.append(blocks.begin(), blocks.end());
  }
  void addSuccessors(Block *block) { successors.push_back(block); }

  Region *addRegion() { return addRegion(std::make_unique<Region>()); }
  Region *addRegion(std::unique_ptr<Region> region) {
    regions.push_back(std::move(region));
    return regions.back().get();
  }
  void addRegions(MutableArrayRef<std::unique_ptr<Region>> newRegions) {
    for (auto &region : newRegions)
      addRegion(std::move(region));
  }

  Location location;
  InstructionName name;
  SmallVector<Value, 4> operands;
  SmallVector<Type, 2> types;
  NamedAttrList attributes;
  DictionaryAttr propertiesAttr;
  SmallVector<Block *, 1> successors;
  SmallVector<std::unique_ptr<Region>, 0> regions;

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

namespace llvm {
template <>
struct DenseMapInfo<bir::InstructionName> {
  static unsigned getHashValue(bir::InstructionName name) {
    return DenseMapInfo<const void *>::getHashValue(name.getAsOpaquePointer());
  }
  static bool isEqual(bir::InstructionName lhs, bir::InstructionName rhs) {
    return lhs == rhs;
  }
};
} // namespace llvm

#endif // BIR_IR_INSTRUCTIONSUPPORT_H
