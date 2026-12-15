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
#include "llvm/ADT/PointerUnion.h"
#include "llvm/Support/Allocator.h"

namespace bir {
/// A single effect of an operation within a statement. A null storage key
/// denotes the common memory state. Keep the actual reference for clients
/// that can distinguish individual memory locations.
class StorageAccess {
public:
  enum Kind { Read, Write, Unknown };
  Kind getKind() const { return storage.getInt(); }
  Instruction *getOwner() const {
    if (auto *operand = dyn_cast<OpOperand *>(storage.getPointer()))
      return operand->getOwner();
    return cast<OutOfLine *>(storage.getPointer())->owner;
  }
  Value getReference() const {
    if (auto *operand = dyn_cast<OpOperand *>(storage.getPointer()))
      return operand->get();
    return cast<OutOfLine *>(storage.getPointer())->reference;
  }
  Value getStorage() const {
    Value ref = getReference();
    return ref && !ref.getOwner() ? ref : Value();
  }

private:
  friend class StorageAnalysis;
  friend class SSAInfo;
  // Borrow the exact operand slot for ordinary reads and writes. Only
  // implicit effects need a separate record to pair the owner and value.
  struct alignas(8) OutOfLine {
    Instruction *owner;
    Value reference;
  };
  using Pointer = llvm::PointerUnion<OpOperand *, OutOfLine *>;
  llvm::PointerIntPair<Pointer, 2, Kind> storage;

  StorageAccess(Kind kind, OpOperand *operand) : storage(operand, kind) {}
  StorageAccess(Kind kind, Instruction *op, Value ref,
                llvm::BumpPtrAllocator &arena)
      : storage(new (arena.Allocate<OutOfLine>()) OutOfLine{op, ref}, kind) {}
};

static_assert(sizeof(StorageAccess) == sizeof(void *));

/// Collect effects in evaluation order. A shared expression evaluated by a
/// dominating statement is available to later users without another load.
class StorageAnalysis {
public:
  /// Each return observes the caller-specified live-outs after its effects.
  /// Leave this list empty if the caller's observations are unknown.
  StorageAnalysis(ControlFlowGraph &graph, const DominatorTree &tree,
                  ArrayRef<Value> liveOuts = {});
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
  void collectEffects(Instruction *op, Instruction *statement,
                      llvm::SmallVectorImpl<StorageAccess> &accesses);
  ControlFlowGraph &graph;
  llvm::BumpPtrAllocator allocator;
  llvm::DenseMap<Instruction *, Evaluation> evaluations;
  llvm::DenseMap<Instruction *, Instruction *> statements;
};
} // namespace bir

#endif // BIR_ANALYSIS_STORAGE_H
