//===- X86.cpp - X86 architecture -----------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"

#define GET_ATTRDEF_CLASSES
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::X86)

X86::X86(BIRContext *context)
    : Architecture("x86", context, TypeID::get<X86>()) {
#define X86_VALUE(name, width)                                                 \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"
}

void X86::getEffects(
    x86::CPUID, llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &) const {}

ControlFlow X86::getControlFlow(x86::Ret) const {
  return ControlFlow::getReturn();
}

FailureOr<Value> X86::materializeCondition(x86::SubFlagsAttr flags,
                                           OpBuilder &builder,
                                           Instruction *producer,
                                           Attribute condition) const {
  if (!isa<x86::Cmp, x86::Sub, Sub>(producer) ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return failure();

  // CMP and SUB compare the original operands, even if the difference
  // would wrap in the operand width.
  Location loc = producer->getLoc();
  Value lhs = producer->getOperand(0), rhs = producer->getOperand(1);
  if (isa<x86::EqualAttr>(condition))
    return Eq::create(builder, loc, lhs, rhs).getResult();
  if (isa<x86::LessAttr>(condition))
    return SLt::create(builder, loc, lhs, rhs).getResult();
  if (isa<x86::BelowAttr>(condition))
    return ULt::create(builder, loc, lhs, rhs).getResult();
  return failure();
}

FailureOr<Value> X86::materializeCondition(x86::AddFlagsAttr flags,
                                           OpBuilder &builder,
                                           Instruction *producer,
                                           Attribute condition) const {
  if (!isa<x86::Add, Add>(producer) ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return failure();

  Location loc = producer->getLoc();
  Value sum = producer->getResult(0);
  if (isa<x86::EqualAttr>(condition)) {
    Value zero = Constant::create(builder, loc, sum.getType(), 0);
    return Eq::create(builder, loc, sum, zero).getResult();
  }
  // An unsigned addition carried if the sum wrapped below either operand.
  if (isa<x86::BelowAttr>(condition))
    return ULt::create(builder, loc, sum, producer->getOperand(0)).getResult();
  return failure();
}
