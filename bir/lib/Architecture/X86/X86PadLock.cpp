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
  Value enabled =
      b.bitAnd(isPadLockEnabled(),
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

Value X86::Lifter::isPadLockEnabled() {
  Value cr4 = b.load(inst.arch->cr4);
  return b.trunc(b.getI1Type(), b.lshr(cr4, b.constant(cr4.getType(), 9)));
}

Instruction *X86::Lifter::liftMontgomeryMultiply() {
  const X86 &arch = *inst.arch;
  return guardFeature(isPadLockEnabled(), [&] {
    // The address size selects the context pointer only. All five
    // offsets in that context and both progress registers are dwords.
    Value context = getPadLockAddress(operands.padLock.si);
    auto word = b.getI32Type();
    auto buffer = [&](unsigned offset) -> Value {
      Value address = b.load(b.deref(word, b.add(context, offset)));
      if (address.getType() != context.getType())
        address = b.zext(context.getType(), address);
      if (arch.esbase)
        address = b.add(b.load(arch.esbase), address);
      return b.deref(word, address);
    };
    Value inverse = b.load(b.deref(word, context));
    b.create<x86::MontgomeryMultiply>(buffer(4), buffer(8), buffer(16),
                                      buffer(12), buffer(20), inverse,
                                      b.load(arch.ecx), b.load(arch.eax));
    // EAX is unspecified on completion. Choose the initial progress.
    Value zero = b.constant(word, 0);
    b.parallelStore({arch.ecx, arch.edx, arch.eax}, {zero, zero, zero});
  });
}

Value X86::Lifter::isPadLockAligned(Value address) {
  auto type = address.getType();
  return b.eq(b.bitAnd(address, b.constant(type, 15)), b.constant(type, 0));
}

Instruction *X86::Lifter::liftPadLockHash(unsigned width) {
  const X86 &arch = *inst.arch;
  const auto &regs = operands.padLock;
  Value address = getPadLockAddress(regs.di);
  return guardFeature(isPadLockEnabled(), [&] {
    guardTransfer(isPadLockAligned(address), [&] {
      auto word = b.getI64Type();
      auto type = b.getIntegerType(width);
      Value state = b.deref(type, address);
      Value source = b.deref(b.getI8Type(), getPadLockAddress(regs.si));
      Value count = b.load(regs.cx);
      Value progress = b.load(arch.eax);
      if (count.getType() != word)
        count = b.zext(word, count);
      Value digest = b.create<x86::PadLockHash>(type, b.load(state), source,
                                                count, progress);

      // Nano's whole-block mode consumes an unpadded stream. Use the
      // byte count for the unspecified final progress in this mode.
      Value blocks = b.eq(progress, b.constant(b.getI32Type(), -1));
      Value bytes = b.mul(count, 64);
      Value total = b.select(blocks, bytes, count);
      Value step =
          b.select(blocks, bytes, b.sub(count, b.zext(word, progress)));
      if (regs.si.getType() != word)
        step = b.trunc(regs.si.getType(), step);
      // The hash and cipher engines share the cached control word.
      Value flags =
          b.bitAnd(b.load(arch.rflags), b.constant(word, ~(1LL << 30)));
      b.parallelStore({state, regs.si, arch.eax, arch.rflags},
                      {digest, b.add(b.load(regs.si), step),
                       b.trunc(b.getI32Type(), total), flags});
    });
  });
}

Value X86::Lifter::getPadLockControlBit(unsigned bit) {
  Value control = b.load(inst.arch->padlock_cw);
  return b.trunc(b.getI1Type(),
                 b.lshr(control, b.constant(control.getType(), bit)));
}

Instruction *X86::Lifter::liftPadLockCipher() {
  const X86 &arch = *inst.arch;
  const auto &regs = operands.padLock;
  Value src = getPadLockAddress(regs.si);
  Value dst = getPadLockAddress(regs.di);
  auto block = b.getIntegerType(128);
  return guardFeature(isPadLockEnabled(), [&] {
    // When K is set, neither address is touched. In particular a
    // restart need not find the original key schedule in memory.
    Value flags = b.load(arch.rflags);
    Value mask = b.constant(flags.getType(), 1LL << 30);
    Value empty = b.eq(b.bitAnd(flags, mask), b.constant(flags.getType(), 0));
    b.create<scf::If>(empty, [&](OpBuilder &, Location) {
      Value key = getPadLockAddress(regs.bx);
      Value control = getPadLockAddress(regs.dx);
      guardTransfer(isPadLockAligned(b.bitOr(key, control)), [&] {
        Value cw = b.load(b.deref(block, control));
        b.create<x86::LoadPadLockKey>(b.deref(b.getI8Type(), key), cw);
        b.parallelStore({arch.padlock_cw, arch.rflags},
                        {cw, b.bitOr(flags, mask)});
      });
    });

    Value aligned = isPadLockAligned(b.bitOr(src, dst));
    guardTransfer(aligned, [&] {
      b.create<scf::While>(
          [&](OpBuilder &, Location) {
            b.create<scf::Condition>(
                b.ult(b.constant(regs.cx.getType(), 0), b.load(regs.cx)));
          },
          [&](OpBuilder &, Location) {
            Value input = b.load(b.deref(block, src));
            Value output = b.create<x86::PadLockAES>(
                block, input, b.load(arch.padlock_cw), getPadLockControlBit(9));
            b.parallelStore({b.deref(block, dst), regs.si, regs.di, regs.cx},
                            {output, b.add(b.load(regs.si), 16),
                             b.add(b.load(regs.di), 16),
                             b.sub(b.load(regs.cx), 1)});
          });
    });
  });
}
