//===- MIL.cpp - Recover bindings over storage SSA ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/MapVector.h"

using namespace bir;

/// A version passed through a block argument can reach a real read. A
/// dependency on an unknown clobber alone is insufficient evidence.
static bool reachesRead(SSAValue input) {
  SmallVector<SSAValue, 4> pending = {input};
  llvm::SmallDenseSet<SSAValue, 4> visited;
  while (!pending.empty()) {
    SSAValue def = pending.pop_back_val();
    if (!visited.insert(def).second)
      continue;
    for (const SSAOperand &use : def.getUses()) {
      if (auto arg = use.getArgument())
        pending.push_back(arg);
      else if (use.getAccess()->access.getKind() == StorageAccess::Read)
        return true;
    }
  }
  return false;
}

static std::unique_ptr<StackAnalysis> recoverStack(const SSAInfo &ssa) {
  if (auto model =
          dyn_cast_if_present<HasStackInterface>(ssa.getArchitecture()))
    return std::make_unique<StackAnalysis>(ssa, model);
  return nullptr;
}

MILInfo::MILInfo(SSAInfo &ssa, ArrayRef<Value> arguments,
                 const StackAnalysis *providedStack)
    : ssa(ssa), ownedStack(providedStack ? nullptr : recoverStack(ssa)),
      stack(providedStack ? providedStack : ownedStack.get()),
      types(ssa, stack) {
  assert(!ssa.mil && "SSA already has an attached MIL view");
  auto bindArgument = [&](unsigned index, SSAValue def) {
    if (!def || def.isMemory() ||
        !bindings.try_emplace(def, variables.size()).second)
      return;
    variables.push_back(
        {Variable::Argument, index, types.getType(def), def, def.getStorage()});
  };
  if (!arguments.empty()) {
    for (auto [index, input] : llvm::enumerate(arguments))
      bindArgument(index, ssa.getLiveIn(input));
  } else if (auto convention = dyn_cast_if_present<CallingConventionInterface>(
                 ssa.getArchitecture())) {
    // Preserve holes in the argument sequence. If two differently typed
    // inputs name one slot, leave both explicit until their relation is known.
    llvm::SmallMapVector<unsigned, SSAValue, 8> slots;
    for (SSAValue def : ssa.getDefinitions()) {
      if (!def.isLiveIn() || def.isMemory())
        continue;
      auto index = convention.getIntegerArgumentSlot(def.getStorage());
      if (index && reachesRead(def)) {
        auto [it, inserted] = slots.try_emplace(*index, def);
        if (!inserted)
          it->second = {};
      }
    }
    auto ordered = slots.takeVector();
    llvm::sort(ordered, llvm::less_first());
    for (auto [index, def] : ordered)
      bindArgument(index, def);
  }

  unsigned nextTemp = 0;
  for (auto def : ssa.getDefinitions()) {
    if (def.isMemory() || def.isClobber() ||
        (def.isLiveIn() && def.use_empty()))
      continue;
    // The edge operand is the link between alternative definitions. Mere
    // reuse of the same storage after a kill does not connect two lifetimes.
    webs.insert(def);
    for (const SSAOperand &use : def.getUses())
      if (auto arg = use.getArgument())
        webs.unionSets(def, arg);
    if (def.isLiveIn())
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
