//===- Storage.h - Storage and memory accesses ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_STORAGE_H
#define BIR_ANALYSIS_STORAGE_H

#include "bir/Analysis/Dominance.h"

namespace bir {
/// A single effect of an operation within a statement. A null storage key
/// denotes the common memory state. Keep the actual reference for clients
/// that can distinguish individual memory locations.
struct StorageAccess {
  enum Kind { Read, Write, Unknown };
  Kind kind;
  Instruction *operation;
  Value reference;

  Value getStorage() const {
    return reference && !reference.getOwner() ? reference : Value();
  }
};

/// Collect effects in evaluation order. A shared expression evaluated by a
/// dominating statement is available to later users without another load.
class StorageAnalysis {
public:
  StorageAnalysis(ControlFlowGraph &graph, const DominatorTree &tree);
  ControlFlowGraph &getGraph() const { return graph; }
  ArrayRef<StorageAccess> getAccesses(Instruction *statement) const;
  ArrayRef<Instruction *> getExpressions(Instruction *statement) const;

  /// Return the unique evaluation site, or null if ambiguous or unreachable.
  Instruction *getStatement(Instruction *expr) const {
    return statements.lookup(expr);
  }

private:
  struct Evaluation {
    SmallVector<StorageAccess, 2> accesses;
    SmallVector<Instruction *, 4> expressions;
  };
  ControlFlowGraph &graph;
  llvm::DenseMap<Instruction *, Evaluation> evaluations;
  llvm::DenseMap<Instruction *, Instruction *> statements;
};
} // namespace bir

#endif // BIR_ANALYSIS_STORAGE_H
