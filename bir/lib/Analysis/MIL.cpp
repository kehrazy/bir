//===- MIL.cpp - Recover bindings over storage SSA ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Interfaces/DataFlowInterfaces.h"

using namespace bir;

MILInfo::MILInfo(SSAInfo &ssa, ArrayRef<Value> arguments,
                 const StackAnalysis *stack)
    : ssa(ssa), types(ssa, stack), stack(stack) {
  assert(!ssa.mil && "SSA already has an attached MIL view");
  for (auto [index, input] : llvm::enumerate(arguments)) {
    auto def = ssa.getLiveIn(input);
    if (!def || def.isMemory() ||
        !bindings.try_emplace(def, variables.size()).second)
      continue;
    variables.push_back({Variable::Argument, static_cast<unsigned>(index),
                         types.getType(def), def, input});
  }

  unsigned nextTemp = 0;
  for (auto def : ssa.getDefinitions()) {
    if (def.isMemory() || def.isLiveIn() || def.isClobber())
      continue;
    Value expression;
    if (auto store = def.getOwner<StoreOpInterface>())
      expression = store.getSource();
    bindings[def] = variables.size();
    if (expression && expression.getOwner())
      temporaries.try_emplace(expression, variables.size());
    variables.push_back(
        {Variable::Temporary, nextTemp++, types.getType(def), def, expression});
  }

  // Shared subexpressions and individual results of multi-result operations
  // have identity even if no named storage ever holds their value.
  for (auto &block : ssa.getGraph()) {
    for (auto *statement : block.getInstructions()) {
      for (auto *op : ssa.getStorage().getExpressions(statement)) {
        if (!op->getSSA())
          continue;
        for (Value result : op->getResults()) {
          if (result.use_empty() ||
              (op->getNumResults() == 1 && result.hasOneUse()))
            continue;
          if (!temporaries.try_emplace(result, variables.size()).second)
            continue;
          variables.push_back({Variable::Temporary,
                               nextTemp++,
                               types.getType(result),
                               {},
                               result});
        }
      }
    }
  }

  if (stack) {
    for (const auto &object : stack->getObjects()) {
      if (!object.hasUniqueType())
        continue;
      unsigned number = locals.size();
      locals[&object] = variables.size();
      variables.push_back(
          {Variable::Local, number, types.getType(object), {}, {}, &object});
    }
  }
  ssa.mil = this;
}

MILInfo::~MILInfo() { ssa.mil = nullptr; }

const Variable *MILInfo::getVariable(SSAValue def) const {
  auto it = bindings.find(def);
  return it == bindings.end() ? nullptr : &variables[it->second];
}

const Variable *MILInfo::getTemporary(Value result) const {
  auto it = temporaries.find(result);
  return it == temporaries.end() ? nullptr : &variables[it->second];
}

const Variable *MILInfo::getLocal(Value reference) const {
  if (!stack)
    return nullptr;
  auto it = locals.find(stack->getObject(reference));
  return it == locals.end() ? nullptr : &variables[it->second];
}

MILView::operator bool() const {
  return op && getSSA() && getSSA().getInfo().mil;
}

const Variable *MILView::getOperand(unsigned index) const {
  const SSAOperand &operand = getSSA().getOpOperand(index);
  if (!operand.get().isMemory())
    return getInfo().getVariable(operand.get());
  const auto &access = operand.getAccess()->access;
  return access.getKind() == StorageAccess::Read
             ? getInfo().getLocal(access.getReference())
             : nullptr;
}

const Variable *MILView::getResult(unsigned index) const {
  auto result = getSSA().getResult(index);
  if (!result.isMemory())
    return getInfo().getVariable(result);
  const auto &access = result.getAccess().access;
  return access.getKind() == StorageAccess::Write
             ? getInfo().getLocal(access.getReference())
             : nullptr;
}

const MILInfo &MILView::getInfo() const {
  assert(*this && "expected an attached MIL view");
  return *getSSA().getInfo().mil;
}
