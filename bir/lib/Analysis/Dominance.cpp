//===- Dominance.cpp - Dominance and natural loops ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/Dominance.h"
#include "llvm/Support/GenericDomTreeConstruction.h"
#include "llvm/Support/GenericLoopInfoImpl.h"

using namespace bir;

DominatorTree::DominatorTree(ControlFlowGraph &graph) {
  if (!graph.empty())
    recalculate(graph);
}

CFGLoopInfo::CFGLoopInfo(const DominatorTree &tree) {
  if (tree.getRootNode())
    analyze(tree);
}
