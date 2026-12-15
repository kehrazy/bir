//===- X86PadLock.cpp - Lift VIA PadLock instructions ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

Value X86::Lifter::getPadLockAddress(Value base) {
  Operands::MemoryOperand mem{};
  mem.base = base;
  mem.offsetType = cast<IntegerType>(base.getType());
  mem.segmentBase = inst.arch->esbase;
  return mem.getAddress(b, inst.arch->getLinearAddressType());
}

Instruction *X86::Lifter::liftPadLockRandom() {
  const X86 &arch = *inst.arch;
  const auto &regs = operands.padLock;
  bool repeat = inst.getIClass() == XED_ICLASS_REP_XSTORE;
  auto word = b.getI32Type();
  Value config = b.trunc(word, loadMSR(0x110b));
  Value cr4 = b.load(arch.cr4);
  Value osfxsr = b.lshr(cr4, b.constant(cr4.getType(), 9));
  Value enabled =
      b.bitAnd(b.trunc(b.getI1Type(), osfxsr),
               b.trunc(b.getI1Type(), b.lshr(config, b.constant(word, 6))));
  return guardFeature(enabled, [&] {
    Value quality = b.trunc(b.getI2Type(), b.load(arch.edx));
    Value selector = b.zext(word, quality);
    Value status = b.bitAnd(config, b.constant(word, -32));

    auto poll = [&] {
      auto random =
          b.create<x86::PadLockRandom>(b.getI64Type(), b.getI1Type(), quality);
      b.create<scf::If>(random.getAvailable(), [&](OpBuilder &, Location) {
        // A short sample still writes a full dword. Advance only by
        // the random byte count so the next sample covers the padding.
        Value address = getPadLockAddress(regs.di);
        Value full = b.eq(quality, b.constant(b.getI2Type(), 0));
        b.create<scf::If>(
            full,
            [&](OpBuilder &, Location) {
              b.store(b.deref(b.getI64Type(), address), random.getSample());
            },
            [&](OpBuilder &, Location) {
              b.store(b.deref(word, address),
                      b.trunc(word, random.getSample()));
            });
        auto type = regs.di.getType();
        Value step = b.lshr(b.constant(type, 8), b.zext(type, quality));
        Value next = b.add(b.load(regs.di), step);
        if (repeat) {
          Value count = b.load(regs.cx);
          Value left = b.sub(count, b.minui(count, step));
          b.parallelStore({regs.di, regs.cx}, {next, left});
        } else {
          Value bytes = b.lshr(b.constant(word, 8), selector);
          b.parallelStore({regs.di, arch.eax}, {next, b.bitOr(status, bytes)});
        }
      });
    };
    // Empty polls leave the count at zero. The low five bits of the
    // repeated form's final status are unspecified, so use zero there.
    b.parallelStore({arch.edx, arch.eax}, {selector, status});
    if (!repeat)
      return poll();
    b.create<scf::While>(
        [&](OpBuilder &, Location) {
          b.create<scf::Condition>(
              b.ult(b.constant(regs.cx.getType(), 0), b.load(regs.cx)));
        },
        [&](OpBuilder &, Location) { poll(); });
  });
}
