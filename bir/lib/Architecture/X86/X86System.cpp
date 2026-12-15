//===- X86System.cpp - Lift X86 system instructions -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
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
