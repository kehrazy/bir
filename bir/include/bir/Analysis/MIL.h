//===- MIL.h - Recovered variables and temporaries --------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_MIL_H
#define BIR_ANALYSIS_MIL_H

#include "bir/Analysis/Stack.h"
#include "bir/Analysis/TypeInference.h"
#include "llvm/ADT/EquivalenceClasses.h"
#include <memory>

namespace bir {
/// A binding with provenance in the original stream. A temporary identifies
/// a computation, without requiring the exporter to declare a variable.
struct Variable {
  enum Kind { Argument, Temporary, Local };
  Kind kind;
  unsigned number;
  InferredType type;
  SSAValue definition;
  Value expression;
  const StackObject *object = nullptr;

  void printAsOperand(raw_ostream &os) const;
};

/// Recover bindings for storage versions and shared expression results.
/// Preserve distinct definitions until there is evidence for coalescing.
/// Explicit arguments specify the known input order. Otherwise use observed
/// live-in reads and the optional calling convention of this architecture.
/// The SSA and any supplied stack analysis must outlive this view. If the
/// architecture provides a stack, MIL can also recover it directly.
class MILInfo {
public:
  explicit MILInfo(SSAInfo &ssa, ArrayRef<Value> arguments = {},
                   const StackAnalysis *stack = nullptr);
  MILInfo(const MILInfo &) = delete;
  MILInfo &operator=(const MILInfo &) = delete;
  ~MILInfo();

  const SSAInfo &getSSA() const { return ssa; }
  const TypeInference &getTypes() const { return types; }
  const StackAnalysis *getStack() const { return stack; }
  ArrayRef<Variable> getVariables() const { return variables; }
  /// The def-use web connects versions meeting at block arguments. These
  /// values may share a source variable, but remain distinct SSA definitions.
  /// Memory, opaque clobbers and unused live-ins have no web.
  auto getWeb(SSAValue def) const { return webs.members(def); }
  const Variable *getVariable(SSAValue def) const;
  const Variable *getTemporary(Value result) const;
  const Variable *getLocal(Value reference) const;

  void print(raw_ostream &os) const;

private:
  SSAInfo &ssa;
  std::unique_ptr<StackAnalysis> ownedStack;
  const StackAnalysis *stack;
  TypeInference types;
  SmallVector<Variable, 0> variables;
  llvm::EquivalenceClasses<SSAValue> webs;
  llvm::DenseMap<SSAValue, unsigned> bindings;
  llvm::DenseMap<Value, unsigned> temporaries;
  llvm::DenseMap<const StackObject *, unsigned> locals;
};

/// A borrowed view of the same operation as its SSA and IL counterparts.
class MILView {
public:
  explicit operator bool() const;
  Instruction *getIL() const { return op; }
  SSAView getSSA() const { return op->getSSA(); }
  const MILInfo &getInfo() const;
  /// Look up the binding for a storage read or write. The memory input of
  /// a store orders it after earlier effects and does not read the local.
  const Variable *getOperand(unsigned index) const;
  const Variable *getResult(unsigned index) const;

  /// Expression results use the original IL result numbering.
  const Variable *getTemporary(unsigned index) const {
    return getInfo().getTemporary(op->getResult(index));
  }
  ArrayRef<SSAAccess> getAccesses() const { return getSSA().getAccesses(); }

private:
  friend class Instruction;
  explicit MILView(Instruction *op) : op(op) {}
  Instruction *op;
};

static_assert(sizeof(MILView) == sizeof(void *));
inline MILView Instruction::getMIL() { return MILView(this); }
inline MILView SSAView::getMIL() const { return getIL()->getMIL(); }
} // namespace bir

#endif // BIR_ANALYSIS_MIL_H
