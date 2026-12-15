//===- RISCV.td - RISC-V instructions ----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
#define BIR_ARCHITECTURE_RISCV_IL_RISCV_TD

include "bir/IR/OpBase.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def RISCV : Dialect {
  let name = "riscv";
  let cppNamespace = "::bir::riscv";
}

// Conservatively order accesses to the default resource. Each mask
// identifies the device input, device output, read and write sets.
def RISCV_Fence : Op<RISCV, "fence", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Order predecessor accesses before successor accesses";
  let description = [{
    Keep the four-bit mode and both access masks, including the distinction
    between FENCE.TSO and a full read/write fence.
  }];
  let arguments = (ins BIR_IntegerAttr:$mode, BIR_IntegerAttr:$predecessor,
                       BIR_IntegerAttr:$successor);
  let assemblyFormat = "$mode `,` $predecessor `,` $successor attr-dict";
  let hasVerifier = 1;
}

def RISCV_FenceI : Op<RISCV, "fence_i", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Synchronize instruction fetch with prior stores on this hart";
  let assemblyFormat = "attr-dict";
}

#endif // BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
