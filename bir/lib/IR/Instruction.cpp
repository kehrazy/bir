//===- Instruction.cpp - Instruction storage ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Instruction.h"
#include "bir/IR/IRMapping.h"
#include "bir/IR/OpDefinition.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/MathExtras.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::EmptyProperties)

Instruction *Instruction::create(const InstructionState &state) {
  Instruction *op =
      create(state.location, state.name, state.types, state.operands,
             state.attributes.getDictionary(state.location.getContext()),
             state.getRawProperties(), state.regions.size(), state.successors);
  if (op)
    for (auto [region, body] : llvm::zip_equal(op->getRegions(), state.regions))
      region.takeBody(*body);
  return op;
}

Instruction *Instruction::create(Location location, InstructionName name,
                                 ArrayRef<Type> resultTypes,
                                 ValueRange operands, DictionaryAttr attributes,
                                 PropertyRef properties, unsigned numRegions,
                                 BlockRange successors) {
  BIRContext *context = location.getContext();
  assert(name.getContext() == context && "foreign instruction name");
  assert(attributes && attributes.getContext() == context &&
         "invalid dictionary");
  if (successors.size() > UINT32_MAX ||
      llvm::is_contained(successors, nullptr)) {
    bir::emitError(location) << "invalid successor list for '" << name << "'";
    return nullptr;
  }
  if (numRegions > UINT16_MAX) {
    bir::emitError(location) << "too many regions for '" << name << "'";
    return nullptr;
  }
  if (operands.size() > INT32_MAX || resultTypes.size() > UINT32_MAX) {
    bir::emitError(location)
        << "cannot allocate '" << name << "' with " << operands.size()
        << " operands and " << resultTypes.size() << " results";
    return nullptr;
  }
  assert(llvm::all_of(
             resultTypes,
             [&](Type type) { return type && type.getContext() == context; }) &&
         "expected result types in this context");
  unsigned numInline = OpResult::getNumInline(resultTypes.size());
  unsigned numTrailing = OpResult::getNumTrailing(resultTypes.size());
  size_t prefix = prefixAllocSize(numTrailing, numInline);
  bool needsOperands =
      !operands.empty() || !name.hasTrait<OpTrait::ZeroOperands>();
  unsigned opPropertiesAllocSize =
      llvm::alignTo<8>(name.getOpPropertyByteSize());
  size_t size = totalSizeToAlloc<detail::OperandStorage, detail::OpProperties,
                                 BlockOperand, Region, OpOperand>(
      needsOperands, opPropertiesAllocSize, successors.size(), numRegions,
      operands.size());
  auto *storage = static_cast<char *>(
      context->allocate(prefix + size, alignof(Instruction)));
  auto *inst = new (storage + prefix)
      Instruction(location, name, needsOperands, resultTypes.size(),
                  opPropertiesAllocSize, numRegions, successors.size());
  for (auto [operand, successor] :
       llvm::zip_equal(inst->getBlockOperands(), successors))
    new (&operand) BlockOperand(inst, successor);
  for (Region &region : inst->getRegions())
    new (&region) Region(inst);
  if (auto populateDefaults = name.getPopulateDefaultAttrsFn()) {
    NamedAttrList attrs(attributes);
    populateDefaults(name, attrs);
    attributes = attrs.getDictionary(context);
  }
  inst->attrs = attributes;
  if (opPropertiesAllocSize)
    name.initOpProperties(inst->getPropertiesStorage(), properties);

  auto type = resultTypes.begin();
  for (unsigned i = 0; i < numInline; ++i, ++type)
    new (inst->getInlineOpResult(i)) detail::InlineOpResult(*type, i);
  for (unsigned i = 0; i < numTrailing; ++i, ++type)
    new (inst->getOutOfLineOpResult(i)) detail::OutOfLineOpResult(*type, i);

  assert(llvm::all_of(operands,
                      [&](Value operand) {
                        return operand && operand.getContext() == context;
                      }) &&
         "expected operands in this context");
  if (needsOperands)
    new (inst->getTrailingObjects<detail::OperandStorage>())
        detail::OperandStorage(inst, inst->getTrailingObjects<OpOperand>(),
                               operands);
  context->addDestructor(
      inst, [](void *ptr) { static_cast<Instruction *>(ptr)->~Instruction(); });
  return inst;
}

Instruction *Instruction::clone(IRMapping &mapper, CloneOptions options) {
  SmallVector<Value, 8> operands;
  if (options.shouldCloneOperands()) {
    operands.reserve(getNumOperands());
    for (Value operand : getOperands())
      operands.push_back(mapper.lookupOrDefault(operand));
  }

  SmallVector<Block *> successors;
  for (Block *successor : getSuccessors())
    successors.push_back(mapper.lookupOrDefault(successor));

  Instruction *newOp =
      create(getLoc(), getName(), llvm::to_vector(getResultTypes()), operands,
             attrs, getPropertiesStorage(), getNumRegions(), successors);
  mapper.map(this, newOp);
  mapper.map(getResults(), newOp->getResults());
  if (options.shouldCloneRegions())
    for (auto [region, copy] :
         llvm::zip_equal(getRegions(), newOp->getRegions()))
      region.cloneInto(&copy, mapper);
  return newOp;
}

Instruction *Instruction::clone() {
  IRMapping mapper;
  return clone(mapper);
}

void Instruction::remove() {
  assert(block && "instruction has no parent block");
  block->operations.remove(*this);
  block = nullptr;
}

void Instruction::erase() { destroy(); }

Instruction::~Instruction() {
  if (erased)
    return;
  // A rewrite can make an older instruction refer to a younger one.
  for (OpResult result : getResults())
    result.dropAllUses();
  destroy();
}

void Instruction::destroy() {
  assert(!erased && use_empty() && "expected a live instruction with no users");
  if (block)
    remove();
  for (Region &region : getRegions())
    region.~Region();
  for (BlockOperand &operand : getBlockOperands())
    operand.~BlockOperand();
  numRegions = 0;
  numSuccs = 0;
  if (hasOperandStorage)
    getOperandStorage().~OperandStorage();
  if (propertiesStorageSize)
    name.destroyOpProperties(getPropertiesStorage());
  for (OpResult result : getResults()) {
    if (auto *slot = dyn_cast<detail::InlineOpResult>(result.getImpl()))
      slot->~InlineOpResult();
    else
      cast<detail::OutOfLineOpResult>(result.getImpl())->~OutOfLineOpResult();
  }
  hasOperandStorage = false;
  numResults = 0;
  erased = true;
}

void Instruction::copyProperties(PropertyRef rhs) {
  name.copyOpProperties(getPropertiesStorage(), rhs);
}

llvm::hash_code Instruction::hashProperties() {
  return name.hashOpProperties(getPropertiesStorage());
}

void Instruction::setOperands(ValueRange operands) {
  if (LLVM_LIKELY(hasOperandStorage))
    return getOperandStorage().setOperands(this, operands);
  assert(operands.empty() && "setting operands without an operand storage");
}

void Instruction::setOperands(unsigned start, unsigned length,
                              ValueRange operands) {
  assert(start <= getNumOperands() && length <= getNumOperands() - start &&
         "invalid operand range specified");
  if (LLVM_LIKELY(hasOperandStorage))
    return getOperandStorage().setOperands(this, start, length, operands);
  assert(operands.empty() && "setting operands without an operand storage");
}

void Instruction::eraseOperands(const llvm::BitVector &eraseIndices) {
  assert(eraseIndices.size() == getNumOperands());
  if (hasOperandStorage)
    getOperandStorage().eraseOperands(eraseIndices);
}

void Instruction::dropAllReferences() {
  for (BlockOperand &operand : getBlockOperands())
    operand.drop();
  for (Region &region : getRegions())
    region.dropAllReferences();
  for (OpOperand &operand : getOpOperands())
    operand.drop();
}

//===----------------------------------------------------------------------===//
// Diagnostics
//===----------------------------------------------------------------------===//

InFlightDiagnostic Instruction::emitError(const Twine &message) {
  return bir::emitError(getLoc(), message);
}

InFlightDiagnostic Instruction::emitOpError(const Twine &message) {
  return emitError() << "'" << getName() << "' op " << message;
}

InFlightDiagnostic Instruction::emitWarning(const Twine &message) {
  return bir::emitWarning(getLoc(), message);
}

InFlightDiagnostic Instruction::emitRemark(const Twine &message) {
  return bir::emitRemark(getLoc(), message);
}

InFlightDiagnostic Instruction::emitNote(const Twine &message) {
  return bir::emitNote(getLoc(), message);
}

InFlightDiagnostic OpState::emitError(const Twine &message) {
  return getInstruction()->emitError(message);
}

InFlightDiagnostic OpState::emitOpError(const Twine &message) {
  return getInstruction()->emitOpError(message);
}

InFlightDiagnostic OpState::emitWarning(const Twine &message) {
  return getInstruction()->emitWarning(message);
}

InFlightDiagnostic OpState::emitRemark(const Twine &message) {
  return getInstruction()->emitRemark(message);
}

InFlightDiagnostic OpState::emitNote(const Twine &message) {
  return getInstruction()->emitNote(message);
}

//===----------------------------------------------------------------------===//
// Trait verification
//===----------------------------------------------------------------------===//

LogicalResult OpTrait::impl::verifyZeroOperands(Instruction *op) {
  if (op->getNumOperands() != 0)
    return op->emitOpError() << "requires zero operands";
  return success();
}

LogicalResult OpTrait::impl::verifyOneOperand(Instruction *op) {
  if (op->getNumOperands() != 1)
    return op->emitOpError() << "requires a single operand";
  return success();
}

LogicalResult OpTrait::impl::verifyNOperands(Instruction *op,
                                             unsigned numOperands) {
  if (op->getNumOperands() != numOperands) {
    return op->emitOpError() << "expected " << numOperands
                             << " operands, but found " << op->getNumOperands();
  }
  return success();
}

LogicalResult OpTrait::impl::verifyAtLeastNOperands(Instruction *op,
                                                    unsigned numOperands) {
  if (op->getNumOperands() < numOperands)
    return op->emitOpError()
           << "expected " << numOperands << " or more operands, but found "
           << op->getNumOperands();
  return success();
}

LogicalResult OpTrait::impl::verifyZeroResults(Instruction *op) {
  if (op->getNumResults() != 0)
    return op->emitOpError() << "requires zero results";
  return success();
}

LogicalResult OpTrait::impl::verifyOneResult(Instruction *op) {
  if (op->getNumResults() != 1)
    return op->emitOpError() << "requires one result";
  return success();
}

LogicalResult OpTrait::impl::verifyNResults(Instruction *op,
                                            unsigned numResults) {
  if (op->getNumResults() != numResults)
    return op->emitOpError() << "expected " << numResults << " results";
  return success();
}

LogicalResult OpTrait::impl::verifyAtLeastNResults(Instruction *op,
                                                   unsigned numResults) {
  if (op->getNumResults() < numResults)
    return op->emitOpError() << "expected " << numResults << " or more results";
  return success();
}

LogicalResult OpTrait::impl::verifySameTypeOperands(Instruction *op) {
  // Zero or one operand always have the "same" type.
  unsigned nOperands = op->getNumOperands();
  if (nOperands < 2)
    return success();

  auto type = op->getOperand(0).getType();
  for (auto opType : llvm::drop_begin(op->getOperandTypes(), 1))
    if (opType != type)
      return op->emitOpError() << "requires all operands to have the same type";
  return success();
}

LogicalResult
OpTrait::impl::verifySameOperandsAndResultType(Instruction *op,
                                               unsigned numOperands) {
  if (failed(verifyAtLeastNOperands(op, 1)) ||
      failed(verifyAtLeastNResults(op, 1)))
    return failure();

  Type type = op->getResult(0).getType();
  for (unsigned i = 0; i < numOperands; ++i) {
    Value operand = op->getOperand(i);
    if (operand.getType() == type)
      continue;
    auto error = op->emitOpError()
                 << "operand #" << i << " has type " << operand.getType()
                 << ", expected " << type;
    if (auto *owner = operand.getOwner())
      error.attachNote(owner->getLoc())
          << "operand #" << i << " is a result of '" << owner->getName() << "'";
    return error;
  }
  for (auto [i, result] : llvm::enumerate(op->getResults()))
    if (result.getType() != type)
      return op->emitOpError() << "result #" << i << " has type "
                               << result.getType() << ", expected " << type;
  return success();
}

void Instruction::setAttr(StringAttr name, Attribute value) {
  assert(name && name.getContext() == getContext() && "invalid attribute name");
  assert(value && value.getContext() == getContext() &&
         "invalid attribute value");
  NamedAttrList attributes(attrs);
  if (attributes.set(name, value) != value)
    attrs = attributes.getDictionary(getContext());
}

Attribute Instruction::removeAttr(StringAttr name) {
  NamedAttrList attributes(attrs);
  Attribute removedAttr = attributes.erase(name);
  if (removedAttr)
    attrs = attributes.getDictionary(getContext());
  return removedAttr;
}

LogicalResult OpTrait::impl::verifyValueSizeAttr(Instruction *op,
                                                 StringRef attrName,
                                                 StringRef valueGroupName,
                                                 size_t expectedCount,
                                                 ArrayRef<int32_t> sizes) {
  if (llvm::any_of(sizes, [](int32_t element) { return element < 0; }))
    return op->emitOpError("'")
           << attrName << "' attribute cannot have negative elements";

  size_t totalCount = llvm::sum_of(sizes, size_t(0));
  if (totalCount != expectedCount)
    return op->emitOpError()
           << valueGroupName << " count (" << expectedCount
           << ") does not match with the total size (" << totalCount
           << ") specified in attribute '" << attrName << "'";
  return success();
}
