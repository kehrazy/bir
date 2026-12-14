//===- FlagInterfaces.cpp - Deferred flag semantics -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/FlagInterfaces.h"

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
