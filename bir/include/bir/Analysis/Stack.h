//===- Stack.h - Stack offsets and objects ----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_STACK_H
#define BIR_ANALYSIS_STACK_H

#include "bir/Analysis/SSA.h"
#include "bir/Interfaces/ArchitectureInterfaces.h"

namespace bir {
/// A range of bytes relative to the stack pointer on entry. Equal ranges
/// share one object. Partial overlaps and inconsistent types are recorded
/// so clients need not assume independent, typed locals.
struct StackObject {
  unsigned number;
  int64_t offset;
  int64_t size;
  Type type;
  bool overlaps = false;
  SmallVector<const SSAAccess *, 2> accesses;

  bool hasUniqueType() const { return type && !overlaps; }
};

/// Derive stack-relative addresses for an architecture with a native stack.
/// The SSA information must outlive the objects and their access lists.
class StackAnalysis {
public:
  StackAnalysis(const SSAInfo &ssa, HasStackInterface arch, Value entry = {});
  Value getStackPointer() const { return stackPointer; }
  std::optional<int64_t> getOffset(SSAValue def) const {
    return offsets.lookup(def);
  }
  ArrayRef<StackObject> getObjects() const { return objects; }
  const StackObject *getObject(Value reference) const;
  /// Find the last complete stores to this load's stack object on all paths.
  /// An empty result means at least one path has no proven source.
  SmallVector<SSAOpResult, 2> getReachingStores(const SSAAccess &read) const;
  void print(raw_ostream &os) const;

private:
  const SSAInfo &ssa;
  Value stackPointer;
  llvm::DenseMap<SSAValue, std::optional<int64_t>> offsets;
  SmallVector<StackObject, 4> objects;
  llvm::DenseMap<Value, unsigned> byReference;
};
} // namespace bir

#endif // BIR_ANALYSIS_STACK_H
