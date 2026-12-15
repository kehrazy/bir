//===- TypeInference.cpp - Propagate type evidence ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/TypeInference.h"
#include "bir/Interfaces/DataFlowInterfaces.h"

using namespace bir;

TypeInference::TypeInference(const SSAInfo &ssa) : ssa(ssa) {
  using Role = InferredType::Role;
  SmallVector<std::pair<Value, Role>> worklist;
  auto observe = [&](Value value, Role role) {
    auto &roles = expressions[value];
    if (!(roles & role)) {
      roles |= role;
      worklist.emplace_back(value, role);
    }
  };

  for (auto &block : ssa.getGraph()) {
    for (auto *statement : block.getInstructions()) {
      for (auto *op : ssa.getStorage().getExpressions(statement)) {
        if (auto deref = dyn_cast<MemoryReferenceOpInterface>(op))
          observe(deref.getAddress(), Role::Address);
        if (auto model = dyn_cast<SignedOperandsOpInterface>(op))
          for (Value operand : model.getSignedOperands())
            observe(operand, Role::Signed);
        if (auto model = dyn_cast<UnsignedOperandsOpInterface>(op))
          for (Value operand : model.getUnsignedOperands())
            observe(operand, Role::Unsigned);
      }
    }
  }

  while (!worklist.empty()) {
    auto [value, role] = worklist.pop_back_val();
    Instruction *op = value.getOwner();
    if (!op)
      continue;
    // A constant displacement preserves the base's role. Neither operand
    // of an arbitrary sum is necessarily an address.
    if (role == Role::Address)
      if (auto model = dyn_cast<OffsetOpInterface>(op))
        if (Value base = model.getBaseAndOffset().base)
          observe(base, role);
    auto load = dyn_cast<LoadOpInterface>(op);
    if (!load || load.getSource().getOwner() || !op->getSSA())
      continue;
    auto input = op->getSSA().getRead(load.getSource());
    if (!input || (definitions[input] & role))
      continue;
    definitions[input] |= role;
    for (auto def : ssa.getReachingDefinitions(input)) {
      definitions[def] |= role;
      if (auto store = dyn_cast_if_present<StoreOpInterface>(def.getOwner()))
        observe(store.getSource(), role);
    }
  }
}

void TypeInference::print(raw_ostream &os) const {
  for (auto def : ssa.getDefinitions()) {
    if (def.isMemory())
      continue;
    InferredType type = getType(def);
    os << def.getStorage().getName() << '.' << def.getVersion() << " : "
       << type.type;
    if (type.hasRole(InferredType::Address))
      os << " address";
    if (type.hasRole(InferredType::Signed))
      os << " signed";
    if (type.hasRole(InferredType::Unsigned))
      os << " unsigned";
    os << '\n';
  }
}
