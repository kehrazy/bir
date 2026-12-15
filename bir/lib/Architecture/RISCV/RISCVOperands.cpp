//===- RISCVOperands.cpp - RISC-V operand decoding ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "RISCVDecoder.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/Support/MathExtras.h"

using namespace bir;
using namespace bir::riscv;

namespace {
/// Assemble the noncontiguous immediate fields in architectural bit order.
struct Fields {
  uint32_t bits;
  uint32_t get(unsigned hi, unsigned lo) const {
    return (bits >> lo) & llvm::maskTrailingOnes<uint32_t>(hi - lo + 1);
  }
  uint32_t bit(unsigned n) const { return get(n, n); }
  int32_t branch() const {
    return llvm::SignExtend32<13>(bit(31) << 12 | bit(7) << 11 |
                                  get(30, 25) << 5 | get(11, 8) << 1);
  }
  int32_t jump() const {
    return llvm::SignExtend32<21>(bit(31) << 20 | get(19, 12) << 12 |
                                  bit(20) << 11 | get(30, 21) << 1);
  }
  int32_t compressedBranch() const {
    return llvm::SignExtend32<9>(bit(12) << 8 | get(6, 5) << 6 | bit(2) << 5 |
                                 get(11, 10) << 3 | get(4, 3) << 1);
  }
  int32_t compressedJump() const {
    return llvm::SignExtend32<12>(bit(12) << 11 | bit(8) << 10 |
                                  get(10, 9) << 8 | bit(6) << 7 | bit(7) << 6 |
                                  bit(2) << 5 | bit(11) << 4 | get(5, 3) << 1);
  }
};
} // namespace

FailureOr<RISCV::DecodedInstruction>
riscv::decodeOperands(const RISCV &arch, ByteRangeLoc loc, Opcode opcode,
                      StringRef mnemonic, uint32_t bits) {
  Fields f{bits};
  unsigned rd = f.get(11, 7);
  auto build = [&](Opcode op, unsigned dest, unsigned lhs, unsigned rhs,
                   int32_t imm = 0) {
    return RISCV::DecodedInstruction{&arch, loc, op,  mnemonic,
                                     dest,  lhs, rhs, imm};
  };
  if (loc.getLength() == 4) {
    unsigned rs1 = f.get(19, 15), rs2 = f.get(24, 20);
    int32_t imm = llvm::SignExtend32<12>(f.get(31, 20));
    switch (opcode) {
    case Opcode::LUI:
    case Opcode::AUIPC:
      imm = llvm::SignExtend32<32>(bits & 0xfffff000);
      break;
    case Opcode::JAL:
      imm = f.jump();
      break;
    case Opcode::BEQI:
    case Opcode::BNEI:
    case Opcode::BEQ:
    case Opcode::BNE:
    case Opcode::BLT:
    case Opcode::BGE:
    case Opcode::BLTU:
    case Opcode::BGEU:
      imm = f.branch();
      break;
    case Opcode::SB:
    case Opcode::SH:
    case Opcode::SW:
    case Opcode::SD:
      imm = llvm::SignExtend32<12>(f.get(31, 25) << 5 | rd);
      break;
    case Opcode::SH1ADD:
    case Opcode::SH2ADD:
    case Opcode::SH3ADD:
    case Opcode::SH1ADD_UW:
    case Opcode::SH2ADD_UW:
    case Opcode::SH3ADD_UW:
      imm = f.get(14, 13);
      break;
    case Opcode::SLLI_UW:
    case Opcode::BCLRI:
    case Opcode::BEXTI:
    case Opcode::BINVI:
    case Opcode::BSETI:
    case Opcode::RORI:
      imm = f.get(arch.getISA().getXLen() == 32 ? 24 : 25, 20);
      break;
    case Opcode::SLLI:
    case Opcode::SRAI:
    case Opcode::SRLI:
      imm = f.get(25, 20);
      break;
    case Opcode::RORIW:
    case Opcode::SLLIW:
    case Opcode::SRAIW:
    case Opcode::SRLIW:
      imm = rs2;
      break;
    default:
      break;
    }
    return build(opcode, rd, rs1, rs2, imm);
  }

  // Compressed register fields with three bits select x8 through x15.
  // Keep the original location so a linked jump saves PC + 2.
  unsigned dst = 8 + f.get(4, 2), src = 8 + f.get(9, 7);
  unsigned rs2 = f.get(6, 2);
  unsigned shamt = f.bit(12) << 5 | rs2;
  int32_t imm = llvm::SignExtend32<6>(shamt);
  switch (opcode) {
  case Opcode::C_LBU:
  case Opcode::C_SB: {
    int32_t offset = f.bit(5) << 1 | f.bit(6);
    return opcode == Opcode::C_LBU ? build(Opcode::LBU, dst, src, 0, offset)
                                   : build(Opcode::SB, 0, src, dst, offset);
  }
  case Opcode::C_LHU:
  case Opcode::C_LH:
    return build(opcode == Opcode::C_LHU ? Opcode::LHU : Opcode::LH, dst, src,
                 0, f.bit(5) << 1);
  case Opcode::C_SH:
    return build(Opcode::SH, 0, src, dst, f.bit(5) << 1);
  case Opcode::C_ZEXT_B:
    return build(Opcode::ANDI, src, src, 0, 255);
  case Opcode::C_ZEXT_H:
    return build(Opcode::ZEXT_H, src, src, 0);
  case Opcode::C_ZEXT_W:
    return build(Opcode::ADD_UW, src, src, 0);
  case Opcode::C_SEXT_B:
    return build(Opcode::SEXT_B, src, src, 0);
  case Opcode::C_SEXT_H:
    return build(Opcode::SEXT_H, src, src, 0);
  case Opcode::C_SEXT_W:
    if (!rd)
      break;
    return build(Opcode::ADDIW, rd, rd, 0);
  case Opcode::C_NOT:
    return build(Opcode::XORI, src, src, 0, -1);
  case Opcode::C_MUL:
    return build(Opcode::MUL, src, src, dst);
  case Opcode::C_NOP:
    return build(Opcode::ADDI, 0, 0, 0);
  case Opcode::C_ADDI4SPN: {
    unsigned offset =
        f.get(10, 7) << 6 | f.get(12, 11) << 4 | f.bit(5) << 3 | f.bit(6) << 2;
    if (!offset)
      break;
    return build(Opcode::ADDI, dst, 2, 0, offset);
  }
  case Opcode::C_ADDI16SP: {
    int32_t offset =
        llvm::SignExtend32<10>(f.bit(12) << 9 | f.get(4, 3) << 7 |
                               f.bit(5) << 6 | f.bit(2) << 5 | f.bit(6) << 4);
    if (!offset)
      break;
    return build(Opcode::ADDI, 2, 2, 0, offset);
  }
  case Opcode::C_LUI:
    if (!imm)
      break;
    return build(Opcode::LUI, rd, 0, 0, imm * 4096);
  case Opcode::C_LI:
    return build(Opcode::ADDI, rd, 0, 0, imm);
  case Opcode::C_ADDI:
    return build(Opcode::ADDI, rd, rd, 0, imm);
  case Opcode::C_ADDIW:
    if (!rd)
      break;
    return build(Opcode::ADDIW, rd, rd, 0, imm);
  case Opcode::C_MV:
    return build(Opcode::ADD, rd, 0, rs2);
  case Opcode::C_ADD:
    return build(Opcode::ADD, rd, rd, rs2);
  case Opcode::C_SLLI:
    return build(Opcode::SLLI, rd, rd, 0, shamt);
  case Opcode::C_SRLI:
    return build(Opcode::SRLI, src, src, 0, shamt);
  case Opcode::C_SRAI:
    return build(Opcode::SRAI, src, src, 0, shamt);
  case Opcode::C_ANDI:
    return build(Opcode::ANDI, src, src, 0, imm);
  case Opcode::C_AND:
    return build(Opcode::AND, src, src, dst);
  case Opcode::C_OR:
    return build(Opcode::OR, src, src, dst);
  case Opcode::C_XOR:
    return build(Opcode::XOR, src, src, dst);
  case Opcode::C_SUB:
    return build(Opcode::SUB, src, src, dst);
  case Opcode::C_ADDW:
    return build(Opcode::ADDW, src, src, dst);
  case Opcode::C_SUBW:
    return build(Opcode::SUBW, src, src, dst);
  case Opcode::C_LW:
  case Opcode::C_SW: {
    int32_t offset = f.bit(5) << 6 | f.get(12, 10) << 3 | f.bit(6) << 2;
    return opcode == Opcode::C_LW ? build(Opcode::LW, dst, src, 0, offset)
                                  : build(Opcode::SW, 0, src, dst, offset);
  }
  case Opcode::C_LD:
  case Opcode::C_SD: {
    int32_t offset = f.get(6, 5) << 6 | f.get(12, 10) << 3;
    return opcode == Opcode::C_LD ? build(Opcode::LD, dst, src, 0, offset)
                                  : build(Opcode::SD, 0, src, dst, offset);
  }
  case Opcode::C_LWSP:
    if (!rd)
      break;
    return build(Opcode::LW, rd, 2, 0,
                 f.get(3, 2) << 6 | f.bit(12) << 5 | f.get(6, 4) << 2);
  case Opcode::C_LDSP:
    if (!rd)
      break;
    return build(Opcode::LD, rd, 2, 0,
                 f.get(4, 2) << 6 | f.bit(12) << 5 | f.get(6, 5) << 3);
  case Opcode::C_SWSP:
    return build(Opcode::SW, 0, 2, rs2, f.get(8, 7) << 6 | f.get(12, 9) << 2);
  case Opcode::C_SDSP:
    return build(Opcode::SD, 0, 2, rs2, f.get(9, 7) << 6 | f.get(12, 10) << 3);
  case Opcode::C_BEQZ:
    return build(Opcode::BEQ, 0, src, 0, f.compressedBranch());
  case Opcode::C_BNEZ:
    return build(Opcode::BNE, 0, src, 0, f.compressedBranch());
  case Opcode::C_J:
  case Opcode::C_JAL:
    return build(Opcode::JAL, opcode == Opcode::C_JAL, 0, 0,
                 f.compressedJump());
  case Opcode::C_JR:
  case Opcode::C_JALR:
    if (!rd)
      break;
    return build(Opcode::JALR, opcode == Opcode::C_JALR, rd, 0);
  case Opcode::C_EBREAK:
    return build(Opcode::EBREAK, 0, 0, 0);
  default:
    llvm_unreachable("unexpected compressed opcode");
  }
  return emitError(loc) << "reserved encoding of " << mnemonic;
}
