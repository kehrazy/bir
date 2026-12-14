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
    : Architecture("x86", context, TypeID::get<X86>()),
      allFlags(x86::AllFlagsAttr::get(context)) {
#define X86_VALUE(name, width)                                                 \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"
}

void X86::getEffects(
    x86::CPUID, llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &) const {}

ControlFlow X86::getControlFlow(x86::Ret) const {
  return ControlFlow::getReturn();
}

bool x86::AllFlagsAttr::supportsProducer(Instruction *producer) const {
  if (!isa<Add, Sub>(producer))
    return false;
  unsigned width =
      cast<IntegerType>(producer->getResult(0).getType()).getWidth();
  return width == 8 || width == 16 || width == 32 || width == 64;
}

FailureOr<Value> x86::AllFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!producer || !condition || builder.getContext() != getContext() ||
      producer->getContext() != getContext() ||
      condition.getContext() != getContext() ||
      producer->getAttr("flags") != *this ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return failure();

  Location loc = producer->getLoc();
  if (auto sub = dyn_cast<Sub>(producer)) {
    // CMP and SUB compare the original operands even if the difference wraps.
    Value lhs = sub.getLhs(), rhs = sub.getRhs();
    if (isa<EqualAttr>(condition))
      return Eq::create(builder, loc, lhs, rhs).getResult();
    if (isa<LessAttr>(condition))
      return SLt::create(builder, loc, lhs, rhs).getResult();
    if (isa<BelowAttr>(condition))
      return ULt::create(builder, loc, lhs, rhs).getResult();
    return failure();
  }

  auto add = dyn_cast<Add>(producer);
  if (!add)
    return failure();
  Value sum = add.getResult();
  if (isa<EqualAttr>(condition)) {
    Value zero = Constant::create(builder, loc, sum.getType(), 0);
    return Eq::create(builder, loc, sum, zero).getResult();
  }
  // An unsigned addition carried if the sum wrapped below either operand.
  if (isa<BelowAttr>(condition))
    return ULt::create(builder, loc, sum, add.getLhs()).getResult();
  return failure();
}
