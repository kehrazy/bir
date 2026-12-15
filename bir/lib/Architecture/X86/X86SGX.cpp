//===- X86SGX.cpp - Lift enclave operations -------------------------------===//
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

Value X86::Lifter::getSGXFeatures() {
  auto word = b.getI32Type();
  return b.create<x86::CPUID>(b.constant(word, 0x12), b.constant(word, 0))
      .getEax();
}

/// SGX rejects the wrong privilege level with #UD. Check the feature
/// control MSR and paging only after establishing instruction availability.
Instruction *X86::Lifter::guardEnclave(Value supported, unsigned cpl,
                                       uint32_t cr0Mask,
                                       llvm::function_ref<void()> body) {
  const X86 &arch = *inst.arch;
  Value level = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), cpl));
  Value normal = b.eq(b.load(arch.smm), b.constant(b.getI1Type(), 0));
  return guardFeature(b.bitAnd(supported, b.bitAnd(level, normal)), [&] {
    Value control = loadMSR(0x3a);
    Value enabled = b.constant(control.getType(), (1 << 18) | 1);
    Value cr0 = b.load(arch.cr0);
    Value required = b.constant(cr0.getType(), cr0Mask);
    Value locked = b.eq(b.bitAnd(control, enabled), enabled);
    Value ready = b.eq(b.bitAnd(cr0, required), required);
    guardTransfer(b.bitAnd(locked, ready), body);
  });
}

void X86::Lifter::writeEnclaveStatus(Value status) {
  if (inst.arch->is64Bit())
    status = b.zext(b.getI64Type(), status);
  writePlatformStatus(status);
}

Instruction *X86::Lifter::liftEnclaveVirtualization() {
  const X86 &arch = *inst.arch;
  auto word = b.getI32Type();
  Value oss =
      b.trunc(b.getI1Type(), b.lshr(getSGXFeatures(), b.constant(word, 5)));
  Value enabled = b.bitAnd(oss, b.load(arch.vmx));
  return guardEnclave(enabled, 0, 1U << 31, [&] {
    Value secs =
        b.deref(b.getI8Type(), b.load(arch.is64Bit() ? arch.rcx : arch.ecx));
    b.create<scf::IndexSwitch>(
        b.load(arch.eax), ArrayRef<int64_t>{0, 1, 2},
        [&](int64_t leaf) {
          if (leaf == 2) {
            Value ptr = b.load(arch.is64Bit() ? arch.rdx : arch.edx);
            Value context = b.load(b.deref(b.getI64Type(), ptr));
            writeEnclaveStatus(
                b.create<x86::SetEnclaveContext>(word, secs, context));
            return;
          }
          Value page = b.deref(b.getI8Type(),
                               b.load(arch.is64Bit() ? arch.rbx : arch.ebx));
          writeEnclaveStatus(b.create<x86::AdjustVirtualChildren>(
              word, page, secs, b.constant(b.getI1Type(), leaf)));
        },
        [&] { b.trap(b.constant(b.getI8Type(), 13)); });
  });
}
