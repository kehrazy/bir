//===- SCFOps.cpp - Structured control flow -------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Support/MathExtras.h"

using namespace bir;
using namespace bir::scf;

static void ensureTerminator(Region &region, Builder &builder);

static ParseResult
parseSwitchCases(OpAsmParser &p, DenseI64ArrayAttr &cases,
                 llvm::SmallVectorImpl<std::unique_ptr<Region>> &caseRegions,
                 Region &defaultRegion) {
  SmallVector<int64_t> caseValues;
  while (succeeded(p.parseOptionalKeyword("case"))) {
    int64_t value;
    Region &region = *caseRegions.emplace_back(std::make_unique<Region>());
    if (p.parseInteger(value) || p.parseRegion(region))
      return failure();
    ensureTerminator(region, p.getBuilder());
    caseValues.push_back(value);
  }
  cases = p.getBuilder().getDenseI64ArrayAttr(caseValues);
  if (p.parseKeyword("default") || p.parseRegion(defaultRegion))
    return failure();
  ensureTerminator(defaultRegion, p.getBuilder());
  return success();
}

static void printSwitchCases(OpAsmPrinter &p, Instruction *op,
                             ArrayRef<int64_t> cases,
                             MutableArrayRef<Region> caseRegions,
                             Region &defaultRegion) {
  for (auto [value, region] : llvm::zip(cases, caseRegions)) {
    p.printNewline();
    p << "case " << value << ' ';
    p.printRegion(region, op->getNumResults() != 0);
  }
  p.printNewline();
  p << "default ";
  p.printRegion(defaultRegion, op->getNumResults() != 0);
}

#define GET_OP_CLASSES
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"

static void buildBody(OpBuilder &builder, InstructionState &state,
                      llvm::function_ref<void(OpBuilder &, Location)> build) {
  OpBuilder::InsertionGuard guard(builder);
  Region *region = state.addRegion();
  if (!build)
    return;
  Block *body = builder.createBlock(region);
  build(builder, state.location);
  if (body->empty() || !body->back().hasTrait<OpTrait::IsTerminator>()) {
    builder.setInsertionPointToEnd(body);
    Yield::create(builder, state.location);
  }
  if (region == state.regions.front().get())
    if (auto yield = dyn_cast<Yield>(&body->back()))
      state.addTypes(llvm::to_vector(yield->getOperandTypes()));
}

static LogicalResult verifyYields(Instruction *op) {
  for (Region &region : op->getRegions()) {
    for (Block &block : region) {
      if (block.empty() || !isa<Yield>(block.back()))
        return op->emitOpError("expected a block terminated by scf.yield");
      if (!llvm::equal(block.back().getOperandTypes(), op->getResultTypes()))
        return op->emitOpError("expected yielded types to match result types");
    }
  }
  return success();
}

void ExecuteRegion::build(
    OpBuilder &builder, InstructionState &state,
    llvm::function_ref<void(OpBuilder &, Location)> bodyBuilder) {
  buildBody(builder, state, bodyBuilder);
}

LogicalResult ExecuteRegion::verify() { return verifyYields(getInstruction()); }

void ExecuteRegion::getSuccessorRegions(
    Region *from, llvm::SmallVectorImpl<Region *> &successors) {
  successors.push_back(from ? nullptr : &getRegion());
}

void If::getSuccessorRegions(Region *from,
                             llvm::SmallVectorImpl<Region *> &successors) {
  if (from) {
    successors.push_back(nullptr);
    return;
  }
  successors.push_back(&getThenRegion());
  successors.push_back(getElseRegion().empty() ? nullptr : &getElseRegion());
}

void While::getSuccessorRegions(Region *from,
                                llvm::SmallVectorImpl<Region *> &successors) {
  if (from == &getBefore()) {
    successors.push_back(&getAfter());
    successors.push_back(nullptr);
  } else {
    successors.push_back(&getBefore());
  }
}

void IndexSwitch::getSuccessorRegions(
    Region *from, llvm::SmallVectorImpl<Region *> &successors) {
  if (from) {
    successors.push_back(nullptr);
    return;
  }
  for (Region &region : getInstruction()->getRegions())
    successors.push_back(&region);
}

ControlFlow ExecuteRegion::getControlFlow() {
  ControlFlow result = ControlFlow::getFallThrough();
  for (Instruction &op : getRegion().front()) {
    if (auto control = dyn_cast<ControlFlowInterface>(&op)) {
      ControlFlow flow = control.getControlFlow();
      if (flow.getKind() == ControlFlow::Kind::FallThrough)
        continue;
      if (result.getKind() != ControlFlow::Kind::FallThrough)
        return ControlFlow::getStructured();
      result = flow;
    }
  }
  return result;
}

static void ensureTerminator(Region &region, Builder &builder) {
  if (region.empty())
    region.emplaceBlock();
  Block &block = region.back();
  if (!block.empty() && block.back().hasTrait<OpTrait::IsTerminator>())
    return;
  OpBuilder opBuilder(builder.getContext());
  opBuilder.setInsertionPointToEnd(&block);
  Yield::create(opBuilder);
}

ParseResult ExecuteRegion::parse(OpAsmParser &parser,
                                 InstructionState &result) {
  if (parser.parseOptionalArrowTypeList(result.types))
    return failure();

  Region *body = result.addRegion();
  if (parser.parseRegion(*body) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  ensureTerminator(*body, parser.getBuilder());
  return success();
}

void ExecuteRegion::print(OpAsmPrinter &printer) {
  printer.printOptionalArrowTypeList(getResultTypes());
  printer << ' ';
  printer.printRegion(getRegion(), getNumResults() != 0);
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

void If::build(OpBuilder &builder, InstructionState &state, Value condition,
               llvm::function_ref<void(OpBuilder &, Location)> thenBuilder,
               llvm::function_ref<void(OpBuilder &, Location)> elseBuilder) {
  assert(thenBuilder && "expected a then builder");
  state.addOperands(condition);
  buildBody(builder, state, thenBuilder);
  buildBody(builder, state, elseBuilder);
}

LogicalResult If::verify() {
  if (getNumResults() && !elseBlock())
    return emitOpError("must have an else block if defining values");
  return verifyYields(getInstruction());
}

ControlFlow If::getControlFlow() {
  ControlFlow result = ControlFlow::getFallThrough();
  for (Region &region : getInstruction()->getRegions()) {
    for (Block &block : region) {
      for (Instruction &op : block) {
        auto control = dyn_cast<ControlFlowInterface>(&op);
        if (!control)
          continue;
        ControlFlow flow = control.getControlFlow();
        if (flow.getKind() == ControlFlow::Kind::FallThrough)
          continue;
        if (result.getKind() != ControlFlow::Kind::FallThrough ||
            flow.getKind() != ControlFlow::Kind::Jump)
          return ControlFlow::getStructured();
        result = ControlFlow::getConditionalJump(flow.getTarget());
      }
    }
  }
  return result;
}

ParseResult If::parse(OpAsmParser &parser, InstructionState &result) {
  // Create the regions for 'then'.
  result.regions.reserve(2);
  Region *thenRegion = result.addRegion();
  Region *elseRegion = result.addRegion();

  auto &builder = parser.getBuilder();
  Type i1Type = builder.getIntegerType(1);
  if (parser.parseOperand(result.operands.emplace_back(), i1Type))
    return failure();
  // Parse optional results type list.
  if (parser.parseOptionalArrowTypeList(result.types))
    return failure();
  // Parse the 'then' region.
  if (parser.parseRegion(*thenRegion))
    return failure();
  ensureTerminator(*thenRegion, builder);

  // If we find an 'else' keyword then parse the 'else' region.
  if (!parser.parseOptionalKeyword("else")) {
    if (parser.parseRegion(*elseRegion))
      return failure();
    ensureTerminator(*elseRegion, builder);
  }

  // Parse the optional attribute list.
  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();
  return success();
}

void If::print(OpAsmPrinter &printer) {
  printer << " (" << getCondition() << ")";
  printer.printOptionalArrowTypeList(getResultTypes());
  printer << ' ';
  printer.printRegion(getThenRegion(), getNumResults() != 0);
  if (elseBlock()) {
    printer << " else ";
    printer.printRegion(getElseRegion(), getNumResults() != 0);
  }
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

LogicalResult Condition::verify() {
  auto parent = dyn_cast_if_present<While>(getInstruction()->getParentOp());
  if (!parent || getInstruction()->getParentRegion() != &parent.getBefore())
    return emitOpError("expected the before region of scf.while");
  return success();
}

void While::build(
    OpBuilder &builder, InstructionState &state,
    llvm::function_ref<void(OpBuilder &, Location)> beforeBuilder,
    llvm::function_ref<void(OpBuilder &, Location)> afterBuilder) {
  buildBody(builder, state, beforeBuilder);
  buildBody(builder, state, afterBuilder);
}

ParseResult While::parse(OpAsmParser &parser, InstructionState &result) {
  Region *before = result.addRegion();
  Region *after = result.addRegion();
  if (parser.parseRegion(*before) || parser.parseKeyword("do") ||
      parser.parseRegion(*after) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  ensureTerminator(*after, parser.getBuilder());
  return success();
}

void While::print(OpAsmPrinter &printer) {
  printer << ' ';
  printer.printRegion(getBefore());
  printer << " do ";
  printer.printRegion(getAfter(), /*printBlockTerminators=*/false);
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

LogicalResult While::verify() {
  Block &before = getBefore().front();
  if (before.empty() || !isa<Condition>(before.back()))
    return emitOpError("expected the before region to end with scf.condition");
  Block &after = getAfter().front();
  if (after.empty() || !isa<Yield>(after.back()))
    return emitOpError("expected the after region to end with scf.yield");
  if (after.back().getNumOperands())
    return emitOpError("expected scf.yield without operands");
  return success();
}

ControlFlow While::getControlFlow() { return ControlFlow::getStructured(); }

void IndexSwitch::build(OpBuilder &builder, InstructionState &state, Value arg,
                        ArrayRef<int64_t> cases,
                        llvm::function_ref<void(int64_t)> caseBuilder,
                        llvm::function_ref<void()> defaultBuilder) {
  state.addOperands(arg);
  state.addAttribute("cases", builder.getDenseI64ArrayAttr(cases));
  buildBody(builder, state, [&](OpBuilder &, Location) { defaultBuilder(); });
  for (int64_t value : cases)
    buildBody(builder, state,
              [&](OpBuilder &, Location) { caseBuilder(value); });
}

LogicalResult IndexSwitch::verify() {
  if (getCases().size() != getCaseRegions().size())
    return emitOpError("has ")
           << getCaseRegions().size() << " case regions but "
           << getCases().size() << " case values";
  unsigned width = getArg().getType().getWidth();
  llvm::DenseSet<uint64_t> values;
  for (int64_t value : getCases()) {
    if (width < 64 && !llvm::isIntN(width, value) &&
        !llvm::isUIntN(width, value))
      return emitOpError("case value out of range: ") << value;
    uint64_t bits =
        width < 64 ? llvm::maskTrailingOnes<uint64_t>(width) & value : value;
    if (!values.insert(bits).second)
      return emitOpError("has duplicate case value: ") << value;
  }
  return verifyYields(getInstruction());
}

ControlFlow IndexSwitch::getControlFlow() {
  return ControlFlow::getStructured();
}

LogicalResult Yield::verify() {
  Instruction *parent = getInstruction()->getParentOp();
  if (!parent || !isa<If, ExecuteRegion, While, IndexSwitch>(parent))
    return emitOpError("expected a parent scf.if, scf.while, scf.index_switch "
                       "or scf.execute_region");
  return success();
}

void bir::registerSCFDialect(DialectRegistry &registry) {
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"
      >();
}
