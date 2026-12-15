//===- Dominance.h - Dominance and natural loops ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_DOMINANCE_H
#define BIR_ANALYSIS_DOMINANCE_H

#include "bir/Analysis/ControlFlowGraph.h"
#include "llvm/Support/GenericLoopInfo.h"

namespace bir {
class DominatorTree : public llvm::DominatorTreeBase<CFGBlock, false> {
public:
  explicit DominatorTree(ControlFlowGraph &graph);
};

class CFGLoop : public llvm::LoopBase<CFGBlock, CFGLoop> {
  CFGLoop() = default;
  friend class llvm::LoopBase<CFGBlock, CFGLoop>;
  friend class llvm::LoopInfoBase<CFGBlock, CFGLoop>;
};

/// Natural loops of the reachable graph, including nested loops.
class CFGLoopInfo : public llvm::LoopInfoBase<CFGBlock, CFGLoop> {
public:
  explicit CFGLoopInfo(const DominatorTree &tree);
};
} // namespace bir

#endif // BIR_ANALYSIS_DOMINANCE_H
