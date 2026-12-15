//===- RISCVExtension.cpp - RISC-V register and memory transfers ----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "RISCVExtension.h"

using namespace bir;
using namespace bir::riscv;

Instruction *ExtensionLifter::transfer(unsigned size, bool store,
                                       bool integerPair) {
  unsigned base = rs1, reg = store ? rs2 : rd;
  int32_t offset;
  if (inst.loc.getLength() == 4) {
    unsigned immediate = store ? (field(31, 25) << 5) | rd : field(31, 20);
    offset = llvm::SignExtend32<12>(immediate);
  } else if (field(1, 0) == 0) {
    // Compressed register-relative offsets are scaled by the transfer size.
    base = 8 + field(9, 7);
    reg = 8 + field(4, 2);
    offset = field(12, 10) << 3 | field(5, 5) << 6 |
             field(6, 6) << (size == 32 ? 2 : 7);
  } else {
    base = 2;
    reg = store ? field(6, 2) : rd;
    if (store)
      offset = size == 32 ? field(8, 7) << 6 | field(12, 9) << 2
                          : field(9, 7) << 6 | field(12, 10) << 3;
    else
      offset = field(12, 12) << 5 |
               (size == 32 ? field(3, 2) << 6 | field(6, 4) << 2
                           : field(4, 2) << 6 | field(6, 5) << 3);
  }

  Value address = x(base);
  if (offset)
    address = b.add(address, imm(offset));
  auto ref = b.deref(b.getIntegerType(size), address);
  if (store)
    return b.store(ref, integerPair ? readPair(reg) : readFP(reg, size, true));
  Value value = b.load(ref);
  if (!integerPair)
    return writeFP(reg, value);
  if (!reg)
    return value.getOwner();
  return b.store(pair(reg), value);
}

/// Zcmp encodes a prefix of ra, s0, ..., s11. The last code point
/// includes both s10 and s11. There is no list ending in s10.
SmallVector<Value, 13> ExtensionLifter::savedRegisters() const {
  unsigned list = field(7, 4);
  unsigned count = list == 15 ? 13 : list - 3;
  SmallVector<Value, 13> regs{arch.getX(1)};
  for (unsigned index = 0; index + 1 < count; ++index)
    regs.push_back(saved(index));
  return regs;
}

Value ExtensionLifter::stackAdjustment() {
  unsigned bytes = savedRegisters().size() * (word.getWidth() / 8);
  return imm(llvm::alignTo(bytes, 16u) + field(3, 2) * 16);
}

Instruction *ExtensionLifter::tableJump() {
  unsigned index = field(9, 2);
  Value base = b.bitAnd(b.load(csr(0x017)), imm(-64));
  Value address = b.add(base, imm(index * (word.getWidth() / 8)));
  Value target = b.load(b.deref(word, address));
  if (index < 32)
    return b.jump(target);
  return b.call(target);
}

Value ExtensionLifter::vectorGroup(unsigned base, unsigned count) {
  SmallVector<Value, 8> registers;
  for (unsigned index = base; index < base + count; ++index)
    registers.push_back(arch.getV(index));
  auto reg = llvm::cast<VectorType>(registers.front().getType());
  auto storage =
      b.getVectorType({count, reg.getShape()[0]}, reg.getElementType());
  return b.create<VectorGroup>(RefType::get(storage), registers);
}
