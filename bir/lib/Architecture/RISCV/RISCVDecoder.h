//===- RISCVDecoder.h - RISC-V decoder tables -------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_RISCV_RISCVDECODER_H
#define BIR_LIB_ARCHITECTURE_RISCV_RISCVDECODER_H

#include "bir/Architecture/RISCV/RISCV.h"

namespace bir {
class DialectRegistry;
}
namespace bir::riscv {
#define GET_RISCV_OPCODES
#include "bir/Architecture/RISCV/RISCVDecoder.inc"

FailureOr<RISCV::DecodedInstruction>
decodeOperands(const RISCV &arch, ByteRangeLoc loc, Opcode opcode,
               StringRef mnemonic, uint32_t bits);
} // namespace bir::riscv

#endif // BIR_LIB_ARCHITECTURE_RISCV_RISCVDECODER_H
