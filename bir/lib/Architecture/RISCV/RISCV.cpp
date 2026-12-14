//===- RISCV.cpp - RISCV architecture -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/IR/BuiltinOps.h"

#define GET_OP_CLASSES
#include "bir/Architecture/RISCV/IL/RISCVOps.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::RISCV)

RISCV::RISCV(BIRContext *context)
    : Architecture("riscv", context, TypeID::get<RISCV>()) {
  IntegerType type = IntegerType::get(context, 64);
  for (auto [index, reg] : llvm::enumerate(registers))
    reg = addValue(("x" + Twine(index + 1)).str(), type);
}

Value RISCV::getX(unsigned index) const {
  assert(index < 32 && "invalid integer register");
  if (index)
    return registers[index - 1];

  OpBuilder builder(getContext());
  return builder.constant(builder.getI64Type(), 0);
}

LogicalResult riscv::J::verify() {
  if (getTarget().getType().getWidth() != 64)
    return emitOpError("expected a 64-bit target address");
  return success();
}

ControlFlow RISCV::getControlFlow(riscv::J jump) const {
  return ControlFlow::getJump(jump.getTarget().getValue().getZExtValue());
}

ControlFlow RISCV::getControlFlow(riscv::Ret) const {
  return ControlFlow::getReturn();
}
