//===- X86System.cpp - Lift X86 system instructions -----------------------===//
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

/// Both halves must come from the same observation of a changing counter.
Instruction *X86::Lifter::writeEDXEAX(Value value, Value auxiliary) {
  const X86 &arch = *inst.arch;
  Value low = b.trunc(b.getI32Type(), value);
  Value high =
      b.trunc(b.getI32Type(), b.lshr(value, b.constant(b.getI64Type(), 32)));
  if (auxiliary)
    return b.parallelStore({arch.eax, arch.edx, arch.ecx},
                           {low, high, auxiliary});
  return b.parallelStore({arch.eax, arch.edx}, {low, high});
}

/// Legacy forms transfer EDX:EAX and select the register with ECX.
/// Explicit forms always put the index before the value in the input list.
Instruction *X86::Lifter::liftMSR(bool write, bool user) {
  const X86 &arch = *inst.arch;
  bool implicit = operands.inputs.empty();
  Value index = implicit ? Value(b.load(arch.ecx)) : readOperand(0);
  auto type = RefType::get(b.getI64Type());
  Value ref;
  if (user) {
    if (index.getType() != b.getI64Type())
      index = b.zext(b.getI64Type(), index);
    ref = b.create<x86::UserMSR>(type, index);
  } else {
    ref = b.create<x86::MSR>(type, index);
  }
  if (!write) {
    Value value = b.load(ref);
    return implicit ? writeEDXEAX(value) : writeOperand(0, value);
  }
  Value value =
      implicit ? join(b.load(arch.edx), b.load(arch.eax)) : readOperand(1);
  auto store = b.store(ref, value);
  if (inst.getIClass() == XED_ICLASS_WRMSRNS)
    store->setAttr("x86.ordering", b.getAttr<x86::NonSerializingAttr>());
  return store;
}

Instruction *X86::Lifter::liftMachineStatus() {
  Value cr0 = inst.arch->cr0, old = b.load(cr0);
  Type type = cr0.getType();
  if (inst.getIClass() == XED_ICLASS_SMSW) {
    // Memory receives only the low word. A register can read all of CR0.
    Type dest = getElementTypeOrSelf(getStorage(operands.outputs[0]).getType());
    if (dest != type)
      old = b.trunc(dest, old);
    return writeOperand(0, old);
  }
  if (inst.getIClass() == XED_ICLASS_CLTS)
    return b.store(cr0, b.bitAnd(old, b.constant(type, ~8)));

  // LMSW replaces TS, EM and MP. It can set PE but cannot clear it.
  Value source = b.zext(type, readOperand(0));
  Value bits = b.bitAnd(source, b.constant(type, 15));
  return b.store(cr0, b.bitOr(b.bitAnd(old, b.constant(type, ~14)), bits));
}

/// Check the reserved input registers before committing a system transfer.
/// Instruction availability and privilege are properties of the execution
/// environment. Model the register-dependent #GP independently of them.
static Instruction *guardTransfer(ImplicitLocOpBuilder &b, Value valid,
                                  llvm::function_ref<void()> transfer) {
  return b.create<scf::If>(
      valid, [&](OpBuilder &, Location) { transfer(); },
      [&](OpBuilder &, Location) { b.trap(b.constant(b.getI8Type(), 13)); });
}

Instruction *X86::Lifter::liftExtendedControl(bool write) {
  const X86 &arch = *inst.arch;
  Value index = b.load(arch.ecx);
  Value zero = b.eq(index, b.constant(b.getI32Type(), 0));
  if (write) {
    // XCR0 is the only writable index. Its x87 bit must stay set.
    Value low = b.load(arch.eax);
    Value valid = b.bitAnd(zero, b.trunc(b.getI1Type(), low));
    return guardTransfer(
        b, valid, [&] { b.store(arch.xcr0, join(b.load(arch.edx), low)); });
  }

  // XGETBV(1) reports only enabled components in use. It does not read
  // a second control register.
  Value valid = b.ult(index, b.constant(b.getI32Type(), 2));
  return guardTransfer(b, valid, [&] {
    Value enabled = b.load(arch.xcr0);
    Value active = b.bitAnd(enabled, b.load(arch.xinuse));
    writeEDXEAX(b.select(zero, enabled, active));
  });
}

Instruction *X86::Lifter::liftProtectionKeys(bool write) {
  const X86 &arch = *inst.arch;
  Value reserved = b.load(arch.ecx);
  if (write)
    reserved = b.bitOr(reserved, b.load(arch.edx));
  Value zero = b.constant(b.getI32Type(), 0);
  return guardTransfer(b, b.eq(reserved, zero), [&] {
    if (write)
      b.store(arch.pkru, b.load(arch.eax));
    else
      b.parallelStore({arch.eax, arch.edx}, {b.load(arch.pkru), zero});
  });
}
