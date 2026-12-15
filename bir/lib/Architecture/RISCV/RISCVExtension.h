//===- RISCVExtension.h - RISC-V extension operands -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_RISCV_RISCVEXTENSION_H
#define BIR_LIB_ARCHITECTURE_RISCV_RISCVEXTENSION_H

#include "RISCVDecoder.h"
#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/Support/MathExtras.h"

namespace bir::riscv {
/// Shared operand access for generated extension instructions. Decoded
/// fields never enter the IR as instruction encodings.
class ExtensionLifter {
public:
  ExtensionLifter(const RISCV::DecodedInstruction &inst, OpBuilder &builder)
      : inst(inst), arch(*inst.arch), b(inst.loc, builder),
        word(b.getIntegerType(arch.getISA().getXLen())), rd(inst.rd),
        rs1(inst.rs1), rs2(inst.rs2) {}

  unsigned field(unsigned high, unsigned low) const {
    return (inst.bits >> low) &
           llvm::maskTrailingOnes<uint32_t>(high - low + 1);
  }
  Value imm(int64_t value) { return b.constant(word, value); }
  Value x(unsigned index) {
    if (!index)
      return imm(0);
    return b.load(arch.getX(index));
  }
  IntegerType pairType() { return b.getIntegerType(2 * word.getWidth()); }
  Value pair(unsigned index) {
    return b.create<RegisterPair>(RefType::get(pairType()), arch.getX(index),
                                  arch.getX(index + 1));
  }
  Value readPair(unsigned index) {
    if (!index)
      return b.constant(pairType(), 0);
    return b.load(pair(index));
  }
  Instruction *writePair(Value value) {
    if (!rd)
      return value.getOwner();
    return b.store(pair(rd), value);
  }

  Value v(unsigned index) { return b.load(arch.getV(index)); }
  Value f(unsigned index) { return b.load(arch.getF(index)); }
  Value csr(unsigned index) { return arch.getCSR(index); }
  Value mask() { return field(25, 25) ? Value() : v(0); }
  /// With rs1=x0, rd selects between preserving VL and requesting VLMAX.
  Value avl() {
    if (rs1)
      return x(rs1);
    if (rd)
      return imm(-1);
    return b.load(csr(0xc20));
  }
  /// Discarding an integer result must preserve the operation's effects.
  Instruction *writeX(Value value) {
    if (!rd)
      return value.getOwner();
    return b.store(arch.getX(rd), value);
  }

  const RISCV::DecodedInstruction &inst;
  const RISCV &arch;
  ImplicitLocOpBuilder b;
  IntegerType word;
  unsigned rd, rs1, rs2;
};
} // namespace bir::riscv

#endif // BIR_LIB_ARCHITECTURE_RISCV_RISCVEXTENSION_H
