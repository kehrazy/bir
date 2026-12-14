//===- SCFOps.cpp - Structured control flow -------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/OpImplementation.h"

#define GET_OP_CLASSES
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"

using namespace bir;
using namespace bir::scf;

void If::build(OpBuilder &builder, InstructionState &state, Value condition,
               llvm::function_ref<void(OpBuilder &, Location)> thenBuilder,
               llvm::function_ref<void(OpBuilder &, Location)> elseBuilder) {
  assert(thenBuilder && "expected a then builder");
  state.addOperands(condition);
  OpBuilder::InsertionGuard guard(builder);
  auto buildBody = [&](Region *region, auto build) {
    Block *body = builder.createBlock(region);
    build(builder, state.location);
    if (body->empty() || !body->back().hasTrait<OpTrait::IsTerminator>()) {
      builder.setInsertionPointToEnd(body);
      Yield::create(builder, state.location);
    }
  };
  Region *thenRegion = state.addRegion();
  buildBody(thenRegion, thenBuilder);
  Region *elseRegion = state.addRegion();
  if (elseBuilder)
    buildBody(elseRegion, elseBuilder);
  if (auto yield = dyn_cast<Yield>(&thenRegion->front().back()))
    state.addTypes(llvm::to_vector(yield->getOperandTypes()));
}

LogicalResult If::verify() {
  if (getNumResults() && !elseBlock())
    return emitOpError("must have an else block if defining values");
  for (Block *block : {thenBlock(), elseBlock()}) {
    if (!block)
      continue;
    if (block->empty() || !isa<Yield>(block->back()))
      return emitOpError("expected a block terminated by scf.yield");
    if (!llvm::equal(block->back().getOperandTypes(),
                     getInstruction()->getResultTypes()))
      return emitOpError("expected yielded types to match result types");
  }
  return success();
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
}

LogicalResult Yield::verify() {
  if (!llvm::isa_and_present<If>(getInstruction()->getParentOp()))
    return emitOpError("expected a parent scf.if");
  return success();
}

void Yield::print(OpAsmPrinter &printer) {
  printer << "yield";
  if (!getValues().empty())
    printer << ' ' << getValues();
}
