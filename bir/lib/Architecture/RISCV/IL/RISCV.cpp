//===- RISCV.cpp - RISC-V instructions ------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "../RISCVDecoder.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"

#define GET_OP_CLASSES
#include "bir/Architecture/RISCV/IL/RISCVOps.cpp.inc"

using namespace bir;

LogicalResult riscv::VectorGroup::verify() {
  OperandRange regs = getRegisters();
  if (regs.size() != 2 && regs.size() != 4 && regs.size() != 8)
    return emitOpError("expected 2, 4 or 8 vector registers");
  auto type = llvm::cast<VectorType>(regs.front().getType());
  if (type.getShape().size() != 1 || type.getShape()[0] < 1 ||
      !llvm::all_of(regs, [&](Value reg) { return reg.getType() == type; }))
    return emitOpError("expected equally sized vector registers");
  auto storage =
      VectorType::get({static_cast<int64_t>(regs.size()), type.getShape()[0]},
                      type.getElementType());
  if (getResult().getType() != RefType::get(storage))
    return emitOpError("expected one row per register in the group");
  return success();
}

LogicalResult riscv::CSR::verify() {
  if (getIndex().getType().getWidth() != 16 ||
      !getIndex().getValue().isIntN(12))
    return emitOpError("expected a 12-bit CSR number stored as i16");
  return success();
}

LogicalResult riscv::Fence::verify() {
  for (IntegerAttr field : {getMode(), getPredecessor(), getSuccessor()})
    if (field.getType().getWidth() != 8 || !field.getValue().isIntN(4))
      return emitOpError("expected four-bit mode and masks stored as i8");
  return success();
}

void bir::registerRISCVDialect(DialectRegistry &registry) {
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Architecture/RISCV/IL/RISCVOps.cpp.inc"
      >();
#define GET_RISCV_REGISTRATIONS
#include "bir/Architecture/RISCV/RISCVDecoder.inc"
}
