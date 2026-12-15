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

Instruction *X86::Lifter::liftPadLockCipher(CipherMode mode) {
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
    Value iv;
    if (mode != CipherMode::ECB) {
      Value address = getPadLockAddress(regs.ax);
      iv = b.deref(block, address);
      // Only the data buffers admit unaligned access under CW[5].
      aligned = b.bitAnd(isPadLockAligned(address),
                         b.bitOr(aligned, getPadLockControlBit(5)));
    }
    guardTransfer(aligned, [&] {
      b.create<scf::While>(
          [&](OpBuilder &, Location) {
            b.create<scf::Condition>(
                b.ult(b.constant(regs.cx.getType(), 0), b.load(regs.cx)));
          },
          [&](OpBuilder &, Location) {
            liftPadLockBlock(mode, b.deref(block, src), b.deref(block, dst),
                             iv);
          });
    });
  });
}

/// Only the final two bytes form the big-endian counter. Carry out of
/// that field must not change the nonce in the low 112 bits.
static Value advanceCounter(OpBuilder &b, Value iv) {
  auto word = b.getI16Type();
  auto type = iv.getType();
  Value shift = b.constant(type, 112);
  Value count = b.trunc(word, b.lshr(iv, shift));
  auto swap = [&](Value n) { return b.fshl(n, n, b.constant(word, 8)); };
  Value next = swap(b.add(swap(count), 1));
  Value nonce = b.trunc(b.getIntegerType(112), iv);
  return b.bitOr(b.zext(type, nonce), b.shl(b.zext(type, next), shift));
}

void X86::Lifter::liftPadLockBlock(CipherMode mode, Value source, Value dest,
                                   Value iv) {
  const auto &regs = operands.padLock;
  Value input = b.load(source);
  Value next = b.add(b.load(regs.di), 16);
  auto commit = [&](Value output, Value state = {}, Value feedback = {}) {
    SmallVector<Value, 5> dests{dest, regs.si, regs.di, regs.cx};
    SmallVector<Value, 5> values{output, b.add(b.load(regs.si), 16), next,
                                 b.sub(b.load(regs.cx), 1)};
    if (state) {
      dests.push_back(state);
      values.push_back(feedback);
    }
    b.parallelStore(dests, values);
  };
  auto cipher = [&](Value value, Value inverse) -> Value {
    return b.create<x86::PadLockAES>(value.getType(), value,
                                     b.load(inst.arch->padlock_cw), inverse);
  };
  if (mode == CipherMode::ECB)
    return commit(cipher(input, getPadLockControlBit(9)));

  Value prev = b.load(iv);
  Value forward = b.constant(b.getI1Type(), 0);
  if (mode == CipherMode::OFB || mode == CipherMode::CTR) {
    Value stream = cipher(prev, forward);
    Value feedback = mode == CipherMode::OFB ? stream : advanceCounter(b, prev);
    return commit(b.bitXor(input, stream), iv, feedback);
  }

  // CBC and CFB feed back the ciphertext even when decrypting in
  // place. In MAC mode every output overwrites the same block.
  next = b.select(getPadLockControlBit(4), b.load(regs.di), next);
  b.create<scf::If>(
      getPadLockControlBit(9),
      [&](OpBuilder &, Location) {
        Value output =
            mode == CipherMode::CBC
                ? b.bitXor(cipher(input, b.constant(b.getI1Type(), 1)), prev)
                : b.bitXor(input, cipher(prev, forward));
        commit(output, iv, input);
      },
      [&](OpBuilder &, Location) {
        Value output = mode == CipherMode::CBC
                           ? cipher(b.bitXor(input, prev), forward)
                           : b.bitXor(input, cipher(prev, forward)).getResult();
        commit(output, regs.ax, b.load(regs.di));
      });
}
