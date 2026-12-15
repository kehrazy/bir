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

namespace {
/// Collect a stack update before committing it. A pop invalidates the old
/// top even if the arithmetic destination was ST(0) itself.
class StackUpdate {
public:
  StackUpdate(OpBuilder &b, const X86 &arch) : b(b), arch(arch) {}

  void set(Value dest, Value value) {
    auto it = llvm::find(destinations, dest);
    if (it != destinations.end()) {
      sources[it - destinations.begin()] = value;
      return;
    }
    destinations.push_back(dest);
    sources.push_back(value);
  }

  Value tag(Value slot) const {
    auto it = llvm::find(arch.st, slot);
    assert(it != std::end(arch.st) && "expected a stack register");
    return arch.ftag[it - std::begin(arch.st)];
  }

  void copy(Value dest, Value src) {
    set(dest, b.load(src));
    set(tag(dest), b.load(tag(src)));
  }

  void clearC1() { set(arch.fc1, b.constant(b.getI1Type(), 0)); }

  void free(Value slot) { set(tag(slot), b.constant(b.getI2Type(), 3)); }

  Instruction *commit(unsigned pops = 0) {
    if (pops) {
      for (unsigned i = 0; i < pops; ++i)
        free(arch.st[i]);
      set(arch.ftop, b.add(b.load(arch.ftop), pops));
    }
    if (destinations.size() == 1)
      return b.store(destinations.front(), sources.front());
    return b.parallelStore(destinations, sources);
  }

private:
  OpBuilder &b;
  const X86 &arch;
  SmallVector<Value, 6> destinations, sources;
};
} // namespace

FailureOr<Instruction *> X86::Lifter::liftX87() {
  const X86 &arch = *inst.arch;
  StackUpdate update(b, arch);
  switch (inst.getIClass()) {
  case XED_ICLASS_FFREE:
  case XED_ICLASS_FFREEP:
    update.free(getStorage(std::get<Operands::Storage>(operands.inputs[0])));
    return update.commit(operands.x87Pops);
  case XED_ICLASS_FXCH: {
    Value other = getStorage(operands.outputs[1]);
    update.copy(arch.st[0], other);
    update.copy(other, arch.st[0]);
    update.clearC1();
    return update.commit();
  }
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
    if (inst.getIClass() == XED_ICLASS_FDECSTP)
      top = b.sub(top, 1);
    else
      top = b.add(top, 1);
    update.set(arch.ftop, top);
    update.clearC1();
    return update.commit();
  }
  default:
    return b.emitError() << "cannot lift " << inst.getIFormName();
  }
}
