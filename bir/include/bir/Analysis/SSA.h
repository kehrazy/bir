//===- SSA.h - SSA over the original expression graph -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_SSA_H
#define BIR_ANALYSIS_SSA_H

#include "bir/Analysis/SSAValue.h"
#include "bir/Analysis/Storage.h"
#include "bir/IR/Object.h"
#include "llvm/Support/Allocator.h"

namespace bir {
class MILInfo;

/// A read consumes a definition. Memory updates and opaque clobbers both
/// consume the previous state and define a new one.
struct SSAAccess {
  StorageAccess access;
  SSAValue input;
  SSAValue output;
};

/// Interpret a verified stream without modifying expressions or use lists.
/// Keep the graph and its instructions alive and unchanged while attached.
/// Only one SSA interpretation can be attached to a statement at a time.
class SSAInfo {
public:
  /// Optional live-outs are implicit reads on returns. They participate in
  /// block argument placement and use lists without changing the IL.
  SSAInfo(ControlFlowGraph &graph, DominatorTree &tree,
          Object architecture = {}, ArrayRef<Value> liveOuts = {});
  SSAInfo(const SSAInfo &) = delete;
  SSAInfo &operator=(const SSAInfo &) = delete;
  ~SSAInfo();

  void print(raw_ostream &os) const;
  Object getArchitecture() const { return architecture; }
  const StorageAnalysis &getStorage() const { return storage; }
  ControlFlowGraph &getGraph() const { return storage.getGraph(); }
  ArrayRef<SSAValue> getDefinitions() const { return definitions; }
  SSAValue getLiveIn(Value key) const { return liveIns.lookup(key); }

  /// Operand i supplies argument i of the successor. A null predecessor
  /// represents entry from the caller, including entry into a loop header.
  ArrayRef<SSAValue> getSuccessorOperands(CFGBlock *from, CFGBlock *to) const;
  ArrayRef<SSAAccess> getAccesses(Instruction *statement) const;

  /// Follow block arguments through cycles to unique writes, unknown
  /// clobbers and live-ins. A clobber terminates precision.
  SmallVector<SSAValue> getReachingDefinitions(SSAValue value) const;

private:
  friend class SSAView;
  friend class MILInfo;
  friend class MILView;
  friend class Instruction;
  void rename(DominatorTree &tree);
  void attach(Instruction *statement);

  Object architecture;
  StorageAnalysis storage;
  MILInfo *mil = nullptr;
  llvm::BumpPtrAllocator allocator;
  llvm::SpecificBumpPtrAllocator<detail::SSAValueImpl> values;
  llvm::SpecificBumpPtrAllocator<SSAOperand> edgeUses;
  SmallVector<SSAValue, 0> definitions;
  llvm::DenseMap<Value, SSAValue> liveIns;
  llvm::DenseMap<std::pair<CFGBlock *, CFGBlock *>, SmallVector<SSAValue, 2>>
      operands;
  llvm::DenseMap<Instruction *, MutableArrayRef<SSAAccess>> accesses;
  llvm::DenseMap<std::pair<Instruction *, Value>, SSAValue> reads;
};

/// A borrowed view of the storage operands and results of one operation.
/// Its expression operands and results remain accessible through getIL().
class SSAView {
public:
  explicit operator bool() const { return op && op->ssa; }
  Instruction *getIL() const { return op; }
  Instruction *getStatement() const;
  const SSAInfo &getInfo() const;
  CFGBlock *getBlock() const;
  /// Effects of this operation alone. For the entire expression DAG, use
  /// getInfo().getAccesses(getStatement()).
  ArrayRef<SSAAccess> getAccesses() const;

  ArrayRef<SSAOperand> getOpOperands() const;
  const SSAOperand &getOpOperand(unsigned index) const {
    return getOpOperands()[index];
  }
  SSAOperandRange getOperands() const {
    auto operands = getOpOperands();
    return SSAOperandRange(operands.data(), operands.size());
  }
  unsigned getNumOperands() const { return getOpOperands().size(); }
  SSAValue getOperand(unsigned index) const {
    return getOpOperand(index).get();
  }
  ArrayRef<SSAOpResult> getResults() const;
  unsigned getNumResults() const { return getResults().size(); }
  SSAOpResult getResult(unsigned index) const { return getResults()[index]; }
  /// Return the first input for this storage. Use getOpOperands() to
  /// distinguish multiple stages of an operation on the same storage.
  SSAValue getRead(Value key) const;
  MILView getMIL() const;

private:
  friend class Instruction;
  explicit SSAView(Instruction *op) : op(op) {}
  Instruction *op;
};

static_assert(sizeof(SSAView) == sizeof(void *));
inline SSAView Instruction::getSSA() { return SSAView(this); }
} // namespace bir

#endif // BIR_ANALYSIS_SSA_H
