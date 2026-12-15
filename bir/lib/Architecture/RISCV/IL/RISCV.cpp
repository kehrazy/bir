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

bool riscv::VectorLength::printPretty(OpAsmPrinter &p) {
  p << "vl";
  if (Value avl = getAvl()) {
    p << " {avl = ";
    if (auto read = avl.getOwner<LoadOpInterface>())
      avl = read.getSource();
    p.printOperand(avl, getResult().getType());
    p << '}';
  }
  return true;
}

LogicalResult riscv::VectorLength::verify() {
  for (Value input : getInstruction()->getOperands())
    if (input.getType() != getResult().getType())
      return emitOpError("expected length and layout inputs of width XLEN");
  auto type = dyn_cast<VectorType>(getVtype());
  if (!type || type.getShape().size() != 1 || !isBitsLike(type))
    return emitOpError("expected a one-dimensional integer vector type");
  unsigned layouts = bool(getLayout()) + getLog2LMUL().has_value() +
                     getUnsupported().has_value();
  if (layouts != 1)
    return emitOpError("expected exactly one vector layout");
  if (auto lmul = getLog2LMUL()) {
    auto element = dyn_cast<IntegerType>(type.getElementType());
    if (lmul->getType().getWidth() != 8 ||
        lmul->getValue().getSExtValue() < -3 ||
        lmul->getValue().getSExtValue() > 3 || !element ||
        !llvm::is_contained(ArrayRef<unsigned>{8, 16, 32, 64},
                            element.getWidth()))
      return emitOpError("invalid vector element width or register grouping");
  } else if (!isa<NoneType>(type.getElementType()) ||
             type.getShape().front() != VectorType::kDynamic ||
             getMaskAgnostic() || getTailAgnostic())
    return emitOpError("cannot infer lanes or policies from an unknown layout");
  return success();
}

LogicalResult riscv::VectorGroup::verify() {
  OperandRange regs = getRegisters();
  if (regs.size() != 2 && regs.size() != 4 && regs.size() != 8)
    return emitOpError("expected 2, 4 or 8 vector registers");
  auto type = llvm::cast<VectorType>(regs.front().getType());
  if (type.getShape().size() != 1 ||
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
