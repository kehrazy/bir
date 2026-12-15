//===- Instruction.h - Arena-allocated instructions -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INSTRUCTION_H
#define BIR_IR_INSTRUCTION_H

#include "bir/IR/Diagnostics.h"
#include "bir/IR/InstructionSupport.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/Support/TrailingObjects.h"

namespace bir {
class IRMapping;
class MILView;
class SSAInfo;
class SSAView;

namespace detail {
struct SSAOpStorage;
/// This is a "tag" used for mapping the properties storage in
/// llvm::TrailingObjects.
enum class OpProperties : char {};
} // namespace detail

/// Results precede the instruction in reverse order. Operands follow it in
/// source order. Growing the operand list beyond the inline capacity moves
/// just the operands out of line. The instruction and its results stay put.
class alignas(8) Instruction final
    : public llvm::ilist_node<Instruction>,
      private llvm::TrailingObjects<Instruction, detail::OperandStorage,
                                    detail::OpProperties, BlockOperand, Region,
                                    OpOperand> {
public:
  Instruction(const Instruction &) = delete;
  Instruction &operator=(const Instruction &) = delete;

  /// Analysis views borrow the original instruction. An empty view indicates
  /// that this instruction has no attached analysis.
  Instruction *getIL() { return this; }
  SSAView getSSA();
  MILView getMIL();

  static Instruction *create(const InstructionState &state);

  /// Create an instruction with an existing dictionary and properties.
  static Instruction *create(Location location, InstructionName name,
                             ArrayRef<Type> resultTypes, ValueRange operands,
                             DictionaryAttr attributes, PropertyRef properties,
                             unsigned numRegions = 0,
                             BlockRange successors = {});

  /// Select which parts of an instruction to copy. With no options enabled,
  /// the clone has empty regions and operand lists.
  class CloneOptions {
  public:
    static CloneOptions all() {
      return CloneOptions().cloneRegions().cloneOperands();
    }

    CloneOptions &cloneRegions(bool enable = true) {
      cloneRegionsFlag = enable;
      return *this;
    }
    bool shouldCloneRegions() const { return cloneRegionsFlag; }

    CloneOptions &cloneOperands(bool enable = true) {
      cloneOperandsFlag = enable;
      return *this;
    }
    bool shouldCloneOperands() const { return cloneOperandsFlag; }

  private:
    bool cloneRegionsFlag = false;
    bool cloneOperandsFlag = false;
  };

  /// Clone this instruction and share its operand expressions unless they
  /// are remapped. Record the new instruction and its results in the map.
  Instruction *clone(IRMapping &mapper,
                     CloneOptions options = CloneOptions::all());
  Instruction *clone();

  /// Unlink this instruction and release its storage. The instruction must
  /// have no users. The arena retains its address until context destruction.
  void remove();
  void erase();
  void destroy();

  Block *getBlock() const { return block; }
  Instruction *getParentOp() const {
    return block ? block->getParentOp() : nullptr;
  }
  Region *getParentRegion() const {
    return block ? block->getParent() : nullptr;
  }
  unsigned getNumSuccessors() const { return numSuccs; }
  MutableArrayRef<BlockOperand> getBlockOperands() {
    return {getTrailingObjects<BlockOperand>(), numSuccs};
  }
  SuccessorRange getSuccessors() { return SuccessorRange(this); }
  Block *getSuccessor(unsigned index) {
    return getBlockOperands()[index].get();
  }
  void setSuccessor(Block *block, unsigned index) {
    getBlockOperands()[index].set(block);
  }

  unsigned getNumRegions() const { return numRegions; }
  MutableArrayRef<Region> getRegions() {
    return {getTrailingObjects<Region>(), numRegions};
  }
  Region &getRegion(unsigned index) { return getRegions()[index]; }

  BIRContext *getContext() const { return name.getContext(); }
  TypeID getTypeID() const { return name.getTypeID(); }
  InstructionName getName() const { return name; }
  Location getLoc() const { return location; }
  void setLoc(Location loc) {
    assert(loc.getContext() == getContext() && "foreign location");
    location = loc;
  }

  void print(raw_ostream &os, OpPrintingFlags flags = {});
  LLVM_DUMP_METHOD void dump();
  LLVM_DUMP_METHOD void dumpPretty();

  InFlightDiagnostic emitError(const Twine &message = {});
  InFlightDiagnostic emitOpError(const Twine &message = {});
  InFlightDiagnostic emitWarning(const Twine &message = {});
  InFlightDiagnostic emitRemark(const Twine &message = {});
  InFlightDiagnostic emitNote(const Twine &message = {});

  template <template <typename> class Trait>
  bool hasTrait() const {
    return name.hasTrait<Trait>();
  }

  DictionaryAttr getAttrDictionary() { return attrs; }
  ArrayRef<NamedAttribute> getAttrs() { return attrs.getValue(); }
  void setAttrs(DictionaryAttr dictionary) {
    assert(dictionary && dictionary.getContext() == getContext() &&
           "invalid dictionary");
    attrs = dictionary;
  }
  void setAttrs(ArrayRef<NamedAttribute> attributes) {
    setAttrs(DictionaryAttr::get(getContext(), attributes));
  }
  Attribute getAttr(StringRef name) { return attrs.get(name); }
  Attribute getAttr(StringAttr name) { return attrs.get(name); }
  template <typename AttrClass, typename NameT>
  AttrClass getAttrOfType(NameT &&name) {
    return llvm::dyn_cast_if_present<AttrClass>(
        getAttr(std::forward<NameT>(name)));
  }
  bool hasAttr(StringAttr name) { return attrs.contains(name); }
  bool hasAttr(StringRef name) { return attrs.contains(name); }
  template <typename AttrClass, typename NameT>
  bool hasAttrOfType(NameT &&name) {
    return static_cast<bool>(
        getAttrOfType<AttrClass>(std::forward<NameT>(name)));
  }

  void setAttr(StringAttr name, Attribute value);
  void setAttr(StringRef name, Attribute value) {
    setAttr(StringAttr::get(getContext(), name), value);
  }
  Attribute removeAttr(StringAttr name);
  Attribute removeAttr(StringRef name) {
    return removeAttr(StringAttr::get(getContext(), name));
  }

  /// Replace native properties using the operation's assembly dictionary.
  LogicalResult setPropertiesFromAttr(DictionaryAttr properties) {
    return name.setPropertiesFromAttr(this, properties);
  }

  /// Returns the properties storage size.
  int getPropertiesStorageSize() const {
    return ((int)propertiesStorageSize) * 8;
  }

  /// Return a generic (but typed) reference to the property type storage.
  PropertyRef getPropertiesStorage() {
    if (propertiesStorageSize)
      return PropertyRef(name.getOpPropertiesTypeID(),
                         getRawPropertiesStorageUnsafe());
    return {};
  }

  PropertyRef getPropertiesStorage() const {
    if (propertiesStorageSize)
      return PropertyRef(
          name.getOpPropertiesTypeID(),
          reinterpret_cast<void *>(const_cast<detail::OpProperties *>(
              getTrailingObjects<detail::OpProperties>())));
    return {};
  }

  /// Returns a pointer to the properties storage (if it exists) with no type
  /// information.
  void *getRawPropertiesStorageUnsafe() {
    return reinterpret_cast<void *>(const_cast<detail::OpProperties *>(
        getTrailingObjects<detail::OpProperties>()));
  }
  void copyProperties(PropertyRef rhs);
  llvm::hash_code hashProperties();

  unsigned getNumOperands() const {
    return LLVM_LIKELY(hasOperandStorage) ? getOperandStorage().size() : 0;
  }
  MutableArrayRef<OpOperand> getOpOperands() {
    if (LLVM_LIKELY(hasOperandStorage))
      return getOperandStorage().getOperands();
    return {};
  }
  OpOperand &getOpOperand(unsigned index) { return getOpOperands()[index]; }
  Value getOperand(unsigned index) { return getOpOperand(index).get(); }
  using operand_range = OperandRange;
  using operand_iterator = operand_range::iterator;
  operand_range getOperands() {
    auto operands = getOpOperands();
    return {operands.data(), static_cast<ptrdiff_t>(operands.size())};
  }
  operand_iterator operand_begin() { return getOperands().begin(); }
  operand_iterator operand_end() { return getOperands().end(); }
  auto getOperandTypes() { return getOperands().getTypes(); }
  void setOperand(unsigned index, Value value) {
    getOpOperand(index).set(value);
  }
  void setOperands(ValueRange operands);
  void setOperands(unsigned start, unsigned length, ValueRange operands);
  void insertOperands(unsigned index, ValueRange operands) {
    setOperands(index, /*length=*/0, operands);
  }
  void eraseOperand(unsigned index) { eraseOperands(index, 1); }
  void eraseOperands(unsigned index, unsigned length) {
    if (length)
      getOperandStorage().eraseOperands(index, length);
  }
  void eraseOperands(const llvm::BitVector &eraseIndices);
  void dropAllReferences();

  unsigned getNumResults() const { return numResults; }
  OpResult getResult(unsigned index) {
    assert(index < numResults && "invalid result number");
    unsigned maxInline = detail::OpResultImpl::getMaxInlineResults();
    if (index < maxInline)
      return OpResult(getInlineOpResult(index));
    return OpResult(getOutOfLineOpResult(index - maxInline));
  }
  using result_range = ResultRange;
  using result_iterator = result_range::iterator;
  result_range getResults() {
    return result_range(numResults ? getInlineOpResult(0) : nullptr,
                        numResults);
  }
  result_iterator result_begin() { return getResults().begin(); }
  result_iterator result_end() { return getResults().end(); }
  auto getResultTypes() { return getResults().getTypes(); }
  using use_iterator = result_range::use_iterator;
  using use_range = result_range::use_range;
  use_iterator use_begin() { return getResults().use_begin(); }
  use_iterator use_end() { return getResults().use_end(); }
  use_range getUses() { return getResults().getUses(); }
  bool use_empty() { return getResults().use_empty(); }

  using user_iterator = result_range::user_iterator;
  using user_range = result_range::user_range;
  user_iterator user_begin() { return getResults().user_begin(); }
  user_iterator user_end() { return getResults().user_end(); }
  user_range getUsers() { return getResults().getUsers(); }
  Type getResultType(unsigned index) { return getResult(index).getType(); }
  Type getType() {
    assert(numResults == 1 && "expected a single result");
    return getResultType(0);
  }

private:
  Instruction(Location location, InstructionName name, bool hasOperandStorage,
              unsigned numResults, unsigned fullPropertiesStorageSize,
              unsigned numRegions, unsigned numSuccs)
      : location(location), name(name), numResults(numResults),
        numSuccs(numSuccs), numRegions(numRegions),
        hasOperandStorage(hasOperandStorage), erased(false),
        propertiesStorageSize(fullPropertiesStorageSize / 8) {}

  ~Instruction();

  static size_t prefixAllocSize(unsigned numOutOfLine, unsigned numInline) {
    return sizeof(detail::OutOfLineOpResult) * numOutOfLine +
           sizeof(detail::InlineOpResult) * numInline;
  }
  detail::InlineOpResult *getInlineOpResult(unsigned number) {
    return reinterpret_cast<detail::InlineOpResult *>(this) - number - 1;
  }
  detail::OutOfLineOpResult *getOutOfLineOpResult(unsigned number) {
    auto *end =
        getInlineOpResult(detail::OpResultImpl::getMaxInlineResults() - 1);
    return reinterpret_cast<detail::OutOfLineOpResult *>(end) - number - 1;
  }

  detail::OperandStorage &getOperandStorage() {
    assert(hasOperandStorage && "expected operand storage");
    return *getTrailingObjects<detail::OperandStorage>();
  }
  const detail::OperandStorage &getOperandStorage() const {
    assert(hasOperandStorage && "expected operand storage");
    return *getTrailingObjects<detail::OperandStorage>();
  }

  friend class SSAInfo;
  friend class SSAView;
  detail::SSAOpStorage *ssa = nullptr;
  friend class Block;
  Block *block = nullptr;
  DictionaryAttr attrs;
  Location location;
  InstructionName name;
  uint32_t numResults;
  uint32_t numSuccs;
  uint16_t numRegions;
  bool hasOperandStorage : 1;
  bool erased : 1;
  /// Size in eight-byte units, including padding before the operands.
  uint8_t propertiesStorageSize;

  friend TrailingObjects;
  size_t numTrailingObjects(OverloadToken<BlockOperand>) const {
    return numSuccs;
  }
  size_t numTrailingObjects(OverloadToken<Region>) const { return numRegions; }
  size_t numTrailingObjects(OverloadToken<detail::OperandStorage>) const {
    return hasOperandStorage ? 1 : 0;
  }
  size_t numTrailingObjects(OverloadToken<detail::OpProperties>) const {
    return getPropertiesStorageSize();
  }
};
inline raw_ostream &operator<<(raw_ostream &os, Instruction &inst) {
  inst.print(os);
  return os;
}
} // namespace bir

namespace llvm {
template <typename T>
struct CastInfo<T, ::bir::Instruction *>
    : ValueFromPointerCast<T, ::bir::Instruction,
                           CastInfo<T, ::bir::Instruction *>> {
  static bool isPossible(::bir::Instruction *inst) { return T::classof(inst); }
};

template <typename T>
struct CastInfo<T, const ::bir::Instruction *>
    : ConstStrippingForwardingCast<T, const ::bir::Instruction *,
                                   CastInfo<T, ::bir::Instruction *>> {};

template <typename T>
struct CastInfo<T, ::bir::Instruction>
    : NullableValueCastFailed<T>,
      DefaultDoCastIfPossible<T, ::bir::Instruction &,
                              CastInfo<T, ::bir::Instruction>> {
  static bool isPossible(::bir::Instruction &inst) { return T::classof(&inst); }
  static T doCast(::bir::Instruction &inst) { return T(&inst); }
};

template <typename T>
struct CastInfo<T, const ::bir::Instruction>
    : ConstStrippingForwardingCast<T, const ::bir::Instruction,
                                   CastInfo<T, ::bir::Instruction>> {};
} // namespace llvm

#endif // BIR_IR_INSTRUCTION_H
