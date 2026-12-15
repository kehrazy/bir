//===- X87.cpp - Lift x87 floating-point instructions ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

FailureOr<Instruction *> X86::Lifter::liftX87() {
  const X86 &arch = *inst.arch;
  switch (inst.getIClass()) {
  case XED_ICLASS_FLDCW:
    return b.store(arch.fcw, readOperand(0)).getInstruction();
  case XED_ICLASS_FNSTCW:
    return writeOperand(0, b.load(arch.fcw));
  case XED_ICLASS_FNSTSW:
    return writeOperand(0, b.load(arch.fsw));
  case XED_ICLASS_FNCLEX: {
    // Clear the exception, stack fault, summary and busy bits. Preserve
    // TOP and the four condition codes.
    Value status = arch.fsw;
    return b
        .store(status,
               b.bitAnd(b.load(status), b.constant(status.getType(), 0x7f00)))
        .getInstruction();
  }
  case XED_ICLASS_FNINIT: {
    // Mark all eight slots empty without destroying their contents.
    return b
        .parallelStore(
            {arch.fcw, arch.fsw, arch.ftw, arch.fop, arch.fip, arch.fdp},
            {b.constant(b.getI16Type(), 0x037f), b.constant(b.getI16Type(), 0),
             b.constant(b.getI16Type(), 0xffff),
             b.constant(arch.fop.getType(), 0),
             b.constant(arch.fip.getType(), 0),
             b.constant(arch.fdp.getType(), 0)})
        .getInstruction();
  }
  case XED_ICLASS_FDECSTP:
  case XED_ICLASS_FINCSTP: {
    // A three-bit add wraps at the physical register file boundary.
    // Rotating the stack leaves every tag and data register intact.
    Value top = b.load(arch.ftop);
    Value one = b.constant(arch.ftop.getType(), 1);
    if (inst.getIClass() == XED_ICLASS_FDECSTP)
      top = b.sub(top, one);
    else
      top = b.add(top, one);
    return b
        .parallelStore({arch.ftop, arch.fc1},
                       {top, b.constant(b.getI1Type(), 0)})
        .getInstruction();
  }
  default:
    return b.emitError() << "cannot lift " << inst.getIFormName();
  }
}
