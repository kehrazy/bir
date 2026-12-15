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
    auto transfer = [&] { guardTransfer(b.bitAnd(locked, ready), body); };
    if (cpl != 3)
      return transfer();
    // ENCLU checks CR0.TS before it can restore extended state.
    Value ts =
        b.trunc(b.getI1Type(), b.lshr(cr0, b.constant(cr0.getType(), 3)));
    b.create<scf::If>(
        ts,
        [&](OpBuilder &, Location) { b.trap(b.constant(b.getI8Type(), 7)); },
        [&](OpBuilder &, Location) { transfer(); });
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
  Value oss = getSGXFeature(5);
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

Value X86::Lifter::getSGXFeature(unsigned bit) {
  Value bits = getSGXFeatures();
  if (bit)
    bits = b.lshr(bits, b.constant(bits.getType(), bit));
  return b.trunc(b.getI1Type(), bits);
}

Instruction *X86::Lifter::liftEnclaveUser() {
  const X86 &arch = *inst.arch;
  return guardEnclave(getSGXFeature(0), 3, (1U << 31) | (1 << 5), [&] {
    b.create<scf::IndexSwitch>(
        b.load(arch.eax), ArrayRef<int64_t>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9},
        [&](int64_t leaf) {
          bool inside = leaf != 2 && leaf != 3;
          Value valid =
              b.eq(b.load(arch.enclave), b.constant(b.getI1Type(), inside));
          if (leaf >= 5)
            valid = b.bitAnd(valid, getSGXFeature(leaf == 9   ? 11
                                                  : leaf == 8 ? 7
                                                              : 1));
          guardTransfer(valid, [&] { liftEnclaveUserLeaf(leaf); });
        },
        [&] { b.trap(b.constant(b.getI8Type(), 13)); });
  });
}

void X86::Lifter::liftEnclaveUserLeaf(int64_t leaf) {
  const X86 &arch = *inst.arch;
  auto word = b.getI32Type();
  Value bx = arch.is64Bit() ? arch.rbx : arch.ebx;
  Value cx = arch.is64Bit() ? arch.rcx : arch.ecx;
  Value dx = arch.is64Bit() ? arch.rdx : arch.edx;
  auto ref = [&](Value address) -> Value {
    return b.deref(b.getI8Type(), b.load(address));
  };
  switch (leaf) {
  case 0:
    b.create<x86::CreateReport>(ref(bx), ref(cx), ref(dx));
    break;
  case 1:
    writeEnclaveStatus(b.create<x86::GetEnclaveKey>(word, ref(bx), ref(cx)));
    break;
  case 2: {
    Value next = b.constant(arch.getLinearAddressType(),
                            inst.loc.getOffset() + inst.loc.getLength());
    b.create<x86::EnterEnclave>(ref(bx), b.load(cx), next);
    break;
  }
  case 3:
    b.create<x86::ResumeEnclave>(ref(bx), b.load(cx));
    break;
  case 4:
    b.create<x86::ExitEnclave>(b.load(bx));
    break;
  case 5:
  case 7:
    writeEnclaveStatus(b.create<x86::AcceptPage>(
        word, ref(bx), ref(cx), leaf == 7 ? ref(dx) : Value()));
    break;
  case 6:
    b.create<x86::ExtendPagePermissions>(ref(bx), ref(cx));
    break;
  case 8:
    writeEnclaveStatus(b.create<x86::VerifyReport>(word, ref(bx)));
    break;
  case 9:
    b.create<x86::PopEnclaveFrame>();
    break;
  default:
    llvm_unreachable("unknown ENCLU leaf");
  }
}

Instruction *X86::Lifter::liftEnclaveSupervisor() {
  const X86 &arch = *inst.arch;
  return guardEnclave(getSGXFeature(0), 0, 1U << 31, [&] {
    static constexpr int64_t functions[] = {0,  1,  2,  3,  4,  5,  6,
                                            7,  8,  9,  10, 11, 12, 13,
                                            14, 15, 16, 17, 18, 19, 24};
    b.create<scf::IndexSwitch>(
        b.load(arch.eax), functions,
        [&](int64_t leaf) {
          if (leaf < 13)
            return liftEnclaveSupervisorLeaf(leaf);
          // SGX2, oversubscription and security version updates are
          // independently enumerated in CPUID.12H.0:EAX.
          unsigned bit = leaf == 24 ? 10 : leaf >= 16 ? 6 : 1;
          guardTransfer(getSGXFeature(bit),
                        [&] { liftEnclaveSupervisorLeaf(leaf); });
        },
        [&] { b.trap(b.constant(b.getI8Type(), 13)); });
  });
}

/// Some successful or redundant requests return a nonzero status in
/// the accumulator and set CF. Other nonzero codes indicate failure.
void X86::Lifter::writeEnclaveFlags(ArrayRef<unsigned> carryCodes) {
  const X86 &arch = *inst.arch;
  Value code = b.load(arch.eax);
  auto word = code.getType();
  Value failed = b.ult(b.constant(word, 0), code);
  if (carryCodes.empty()) {
    b.store(arch.rflags, getFailureFlags(failed));
    return;
  }
  Value carry;
  for (unsigned status : carryCodes) {
    Value match = b.eq(code, b.constant(word, status));
    carry = carry ? b.bitOr(carry, match).getResult() : match;
  }
  auto wide = b.getI64Type();
  Value bits = b.select(carry, b.constant(wide, 1),
                        b.shl(b.zext(wide, failed), b.constant(wide, 6)));
  b.store(arch.rflags, mergeArithmeticFlags(bits));
}

void X86::Lifter::liftEnclaveSupervisorLeaf(int64_t leaf) {
  const X86 &arch = *inst.arch;
  auto word = b.getI32Type();
  Value ax = arch.is64Bit() ? arch.rax : arch.eax;
  Value bx = arch.is64Bit() ? arch.rbx : arch.ebx;
  Value cx = arch.is64Bit() ? arch.rcx : arch.ecx;
  Value dx = arch.is64Bit() ? arch.rdx : arch.edx;
  auto ref = [&](Value reg) -> Value {
    Value address = b.load(reg);
    if (arch.dsbase)
      address = b.add(b.load(arch.dsbase), address);
    return b.deref(b.getI8Type(), address);
  };
  auto extend = [&](Value code) -> Value {
    if (arch.is64Bit())
      return b.zext(b.getI64Type(), code);
    return code;
  };
  auto status = [&](Value code, ArrayRef<unsigned> carryCodes = {}) {
    b.store(ax, extend(code));
    writeEnclaveFlags(carryCodes);
  };
  switch (leaf) {
  case 0:
    b.create<x86::CreateEnclave>(ref(bx), ref(cx));
    break;
  case 1:
    b.create<x86::AddEnclavePage>(ref(bx), ref(cx));
    break;
  case 2:
    status(b.create<x86::InitializeEnclave>(word, ref(bx), ref(cx), ref(dx)));
    break;
  case 3:
    status(b.create<x86::RemoveEnclavePage>(word, ref(cx)));
    break;
  case 4: {
    auto read =
        b.create<x86::ReadDebugPage>(word, bx.getType(), ref(cx), b.load(bx));
    b.parallelStore({ax, bx}, {extend(read.getStatus()), read.getValue()});
    writeEnclaveFlags({});
    break;
  }
  case 5:
    status(b.create<x86::WriteDebugPage>(word, ref(cx), b.load(bx)));
    break;
  case 6:
    b.create<x86::ExtendMeasurement>(ref(bx), ref(cx));
    break;
  case 7:
  case 8:
  case 18:
  case 19:
    status(b.create<x86::LoadEnclavePage>(
        word, ref(bx), ref(cx), ref(dx),
        b.constant(b.getI1Type(), leaf == 7 || leaf == 18),
        b.constant(b.getI1Type(), leaf >= 18)));
    break;
  case 9:
    // Already blocked, not blockable, or an enclave control page.
    status(b.create<x86::BlockEnclavePage>(word, ref(cx)), {3, 5, 18});
    break;
  case 10:
    guardTransfer(b.eq(b.load(bx), b.constant(bx.getType(), 3)),
                  [&] { b.create<x86::AllocateVersionArray>(ref(cx)); });
    break;
  case 11:
    status(b.create<x86::EvictEnclavePage>(word, ref(bx), ref(cx), ref(dx)),
           {12});
    break;
  case 12:
  case 17:
    status(b.create<x86::TrackEnclave>(word, ref(cx),
                                       b.constant(b.getI1Type(), leaf == 17)),
           leaf == 17 ? ArrayRef<unsigned>{27} : ArrayRef<unsigned>{});
    break;
  case 13:
    b.create<x86::AugmentEnclave>(ref(bx), ref(cx));
    break;
  case 14:
    status(b.create<x86::RestrictPage>(word, ref(bx), ref(cx)));
    break;
  case 15:
    status(b.create<x86::ChangePageType>(word, ref(bx), ref(cx)));
    break;
  case 16:
    status(b.create<x86::ReadPageInfo>(word, ref(bx), ref(cx)), {6, 26});
    break;
  case 24:
    status(b.create<x86::UpdateSecurityVersion>(word), {31});
    break;
  default:
    llvm_unreachable("unknown ENCLS leaf");
  }
}
