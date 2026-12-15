//===- SSA.h - SSA over the original expression graph -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_SSA_H
#define BIR_ANALYSIS_SSA_H

#include "bir/Analysis/Storage.h"

namespace bir {
/// A version of a named input or of the common memory state. Live-ins and
/// block arguments have no corresponding instruction in the original IL.
struct SSADefinition {
  enum Kind { LiveIn, BlockArgument, Write, Clobber };
  Kind kind;
  Value storage;
  unsigned version;
  CFGBlock *block = nullptr;
  Instruction *operation = nullptr;
  unsigned argumentNumber = 0;

  bool isMemory() const { return !storage; }
  Type getType() const { return storage ? storage.getType() : Type(); }
};

/// A read consumes a definition. Memory updates and opaque clobbers both
/// consume the previous state and define a new one.
struct SSAAccess {
  StorageAccess access;
  const SSADefinition *input = nullptr;
  const SSADefinition *output = nullptr;
};

/// The user is either an expression or a branch passing a successor operand.
struct SSAUse {
  Instruction *operation;
  CFGBlock *predecessor;
  const SSADefinition *argument;
};

/// Interpret a verified stream without modifying expressions or use lists.
/// Keep the graph and its instructions alive and unchanged while attached.
/// Only one SSA interpretation can be attached to a statement at a time.
class SSAInfo {
public:
  SSAInfo(ControlFlowGraph &graph, DominatorTree &tree);
  SSAInfo(const SSAInfo &) = delete;
  SSAInfo &operator=(const SSAInfo &) = delete;
  ~SSAInfo();

  void print(raw_ostream &os) const;

  const StorageAnalysis &getStorage() const { return storage; }
  ControlFlowGraph &getGraph() const { return storage.getGraph(); }
  auto getDefinitions() const {
    return llvm::make_range(definitions.begin(), definitions.end());
  }
  const SSADefinition *getLiveIn(Value key) const {
    return liveIns.lookup(key);
  }
  ArrayRef<const SSADefinition *> getArguments(CFGBlock *block) const;

  /// Operand i supplies argument i of the successor. A null predecessor
  /// represents entry from the caller, including entry into a loop header.
  ArrayRef<const SSADefinition *> getSuccessorOperands(CFGBlock *from,
                                                       CFGBlock *to) const;
  ArrayRef<SSAAccess> getAccesses(Instruction *statement) const;
  ArrayRef<SSAUse> getUses(const SSADefinition *def) const;

  /// Follow block arguments through cycles to unique writes, unknown
  /// clobbers and live-ins. A clobber terminates precision.
  SmallVector<const SSADefinition *>
  getReachingDefinitions(const SSADefinition *def) const;

private:
  friend class Instruction;
  void rename(DominatorTree &tree);

  StorageAnalysis storage;
  std::deque<SSADefinition> definitions;
  using Definitions = SmallVector<const SSADefinition *, 2>;
  llvm::DenseMap<Value, const SSADefinition *> liveIns;
  llvm::DenseMap<CFGBlock *, Definitions> arguments;
  llvm::DenseMap<std::pair<CFGBlock *, CFGBlock *>, Definitions> operands;
  llvm::DenseMap<Instruction *, SmallVector<SSAAccess, 2>> accesses;
  llvm::DenseMap<const SSADefinition *, SmallVector<SSAUse, 2>> uses;
};

/// An instruction and its interpretation at the original evaluation site.
class SSAView {
public:
  explicit operator bool() const { return info != nullptr; }
  Instruction *getIL() const { return op; }
  Instruction *getStatement() const {
    return info->getStorage().getStatement(op);
  }
  CFGBlock *getBlock() const {
    return info->getGraph().getBlock(getStatement());
  }
  const SSAInfo &getInfo() const { return *info; }
  ArrayRef<SSAAccess> getAccesses() const {
    return info->getAccesses(getStatement());
  }

  /// Return the reaching version for a read by this particular expression.
  const SSADefinition *getRead(Value key) const;

private:
  friend class Instruction;
  SSAView(Instruction *op, const SSAInfo *info) : op(op), info(info) {}
  Instruction *op;
  const SSAInfo *info;
};

inline SSAView Instruction::getSSA() { return SSAView(this, ssa); }
} // namespace bir

#endif // BIR_ANALYSIS_SSA_H
