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
