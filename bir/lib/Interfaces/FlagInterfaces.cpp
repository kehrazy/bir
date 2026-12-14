//===- FlagInterfaces.cpp - Deferred flag semantics -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/FlagInterfaces.h"
#include "bir/IR/InstructionGraphTraits.h"
#include "llvm/ADT/DepthFirstIterator.h"

#include "bir/Interfaces/FlagInterfaces.cpp.inc"
#include "bir/Interfaces/FlagOpInterfaces.cpp.inc"

using namespace bir;

ArrayRef<Attribute> FlagsInterface::getReadFlags() {
  if (auto effects = getFlagsAttr())
    return effects.getReadFlags();
  return {};
}

ArrayRef<Attribute> FlagsInterface::getWrittenFlags() {
  if (auto effects = getFlagsAttr())
    return effects.getWrittenFlags();
  return {};
}

ArrayRef<Attribute> FlagsInterface::getUndefinedFlags() {
  if (auto effects = getFlagsAttr())
    return effects.getUndefinedFlags();
  return {};
}

bool FlagsInterface::isConditional() {
  auto effects = getFlagsAttr();
  return effects && effects.isConditional();
}

FailureOr<Value> FlagsInterface::materializeCondition(OpBuilder &builder,
                                                      Attribute condition) {
  if (auto effects = getFlagsAttr())
    return effects.materializeCondition(builder, getInstruction(), condition);
  return failure();
}

FlagsInterface bir::findReachingFlagWrite(ArrayRef<Instruction *> roots,
                                          Attribute flag) {
  for (Instruction *root : llvm::reverse(roots)) {
    FlagsInterface writer;
    for (auto it = llvm::df_begin(root), end = llvm::df_end(root); it != end;) {
      Instruction *op = *it;
      auto effects = dyn_cast<FlagsInterface>(op);
      if (!effects) {
        ++it;
        continue;
      }
      if (llvm::is_contained(effects.getUndefinedFlags(), flag))
        return nullptr;
      if (!llvm::is_contained(effects.getWrittenFlags(), flag)) {
        ++it;
        continue;
      }
      // A nested region may execute zero times. Its writes cannot supply a
      // definite value outside the region.
      if (writer || effects.isConditional() ||
          op->getParentRegion() != root->getParentRegion())
        return nullptr;
      writer = effects;
      // This write supersedes any writes in its input expressions. Keep
      // looking for independent writes in the other operands.
      it.skipChildren();
    }
    if (writer)
      return writer;
  }
  return nullptr;
}
