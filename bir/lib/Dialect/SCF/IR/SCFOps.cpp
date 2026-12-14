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

#define GET_OP_CLASSES
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"

using namespace bir;
using namespace bir::scf;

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

void ExecuteRegion::print(OpAsmPrinter &printer) {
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

void If::print(OpAsmPrinter &printer) {
  printer << "if (" << getCondition() << ") ";
  printer.printRegion(getThenRegion(), getNumResults() != 0);
  if (elseBlock()) {
    printer << " else ";
    printer.printRegion(getElseRegion(), getNumResults() != 0);
  }
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

LogicalResult Yield::verify() {
  Instruction *parent = getInstruction()->getParentOp();
  if (!parent || !isa<If, ExecuteRegion>(parent))
    return emitOpError("expected a parent scf.if or scf.execute_region");
  return success();
}

void Yield::print(OpAsmPrinter &printer) {
  printer << "yield";
  if (!getValues().empty())
    printer << ' ' << getValues();
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

void bir::registerSCFDialect(DialectRegistry &registry) {
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"
      >();
}
