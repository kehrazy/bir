//===- RISCV.h - RISC-V instructions ----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_RISCV_H
#define BIR_ARCHITECTURE_RISCV_IL_RISCV_H

#include "bir/IR/OpImplementation.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "bir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "bir/Architecture/RISCV/IL/RISCVOps.h.inc"

namespace bir {
class DialectRegistry;
void registerRISCVDialect(DialectRegistry &registry);
} // namespace bir

#endif // BIR_ARCHITECTURE_RISCV_IL_RISCV_H
