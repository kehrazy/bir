//===- TestOps.cpp - Interface test operations ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TestOps.h"
#include "bir/IR/BuiltinOps.h"

#define GET_ATTRDEF_CLASSES
#include "TestAttributes.cpp.inc"

#define GET_OP_CLASSES
#include "TestOps.cpp.inc"

using namespace bir;

ControlFlow test::Halt::getControlFlow() { return ControlFlow::getTrap(); }

bool test::native::SubFlagsAttr::supportsProducer(Instruction *producer) const {
  return isa<Sub>(producer);
}

FailureOr<Value> test::native::SubFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  auto sub = dyn_cast_if_present<Sub>(producer);
  if (!sub || sub.getFlagsAttr() != *this || !condition ||
      builder.getContext() != getContext() ||
      condition.getContext() != getContext() || !isa<SignedLessAttr>(condition))
    return failure();

  return SLt::create(builder, sub.getLoc(), sub.getLhs(), sub.getRhs())
      .getResult();
}
