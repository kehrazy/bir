//===- X86Lift.cpp - Lift X86 instructions to BIR -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

Value X86::getValue(xed_reg_enum_t reg) const {
  switch (reg) {
#define X86_VALUE(name, id, width)                                             \
  case id:                                                                     \
    return name;
#include "bir/Architecture/X86/X86Values.def"
  default:
    return {};
  }
}

class X86::Lifter {
public:
  Lifter(const DecodedInstruction &inst, OpBuilder &builder)
      : inst(inst), xed(inst.xed), b(inst.loc, builder) {}

  FailureOr<Instruction *> lift();

private:
  LogicalResult collectOperands();
  Value readOperand(unsigned index);
  Instruction *writeOperand(unsigned index, Value value);

  const DecodedInstruction &inst;
  const xed_decoded_inst_t &xed;
  ImplicitLocOpBuilder b;
  SmallVector<xed_operand_enum_t, 2> inputs;
  SmallVector<xed_operand_enum_t, 1> outputs;
};

/// Number reads and writes independently. A read-modify-write destination
/// occupies both lists. An APX new data destination occupies only the latter.
LogicalResult X86::Lifter::collectOperands() {
  const xed_inst_t *instruction = xed_decoded_inst_inst(&xed);
  for (unsigned i = 0, e = xed_inst_noperands(instruction); i != e; ++i) {
    const xed_operand_t *operand = xed_inst_operand(instruction, i);
    if (xed_operand_operand_visibility(operand) == XED_OPVIS_SUPPRESSED)
      continue;

    auto name = xed_operand_name(operand);
    if (xed_operand_is_register(name)) {
      auto reg = xed_decoded_inst_get_reg(&xed, name);
      if (!inst.target->getValue(reg))
        return b.emitError()
               << "cannot lift register " << xed_reg_enum_t2str(reg);
    } else if (name != XED_OPERAND_IMM0 && name != XED_OPERAND_RELBR) {
      return b.emitError() << "cannot lift operand " << i << " of "
                           << xed_iform_enum_t2str(inst.getIForm());
    }
    if (xed_operand_read(operand))
      inputs.push_back(name);
    if (xed_operand_written(operand))
      outputs.push_back(name);
  }
  return success();
}

Value X86::Lifter::readOperand(unsigned index) {
  auto name = inputs[index];
  switch (name) {
  case XED_OPERAND_IMM0: {
    uint64_t bits = xed_decoded_inst_get_immediate_is_signed(&xed)
                        ? xed_decoded_inst_get_signed_immediate(&xed)
                        : xed_decoded_inst_get_unsigned_immediate(&xed);
    return b.constant(
        b.getIntegerType(xed_decoded_inst_get_operand_width(&xed)), bits);
  }
  case XED_OPERAND_RELBR:
    return b.constant(b.getIntegerType(inst.getBranchTargetWidth()),
                      *inst.getControlFlow().getTarget());
  default:
    return b.load(inst.target->getValue(xed_decoded_inst_get_reg(&xed, name)));
  }
}

Instruction *X86::Lifter::writeOperand(unsigned index, Value value) {
  auto reg = xed_decoded_inst_get_reg(&xed, outputs[index]);
  return b.store(inst.target->getValue(reg), value);
}

FailureOr<Instruction *> X86::Lifter::lift() {
  if (failed(collectOperands()))
    return failure();

  auto flags = inst.getFlags();
  switch (inst.getIClass()) {
  case XED_ICLASS_ADD: {
    auto lhs = readOperand(0);
    auto rhs = readOperand(1);
    auto sum = b.add(lhs, rhs, flags);
    return writeOperand(0, sum);
  }
  case XED_ICLASS_SUB:
    return writeOperand(0, b.sub(readOperand(0), readOperand(1), flags));
  case XED_ICLASS_CMP:
    return b.sub(readOperand(0), readOperand(1), flags).getInstruction();
  case XED_ICLASS_INC:
    return writeOperand(0, b.add(readOperand(0), 1, flags));
  case XED_ICLASS_DEC:
    return writeOperand(0, b.sub(readOperand(0), 1, flags));
  case XED_ICLASS_MOV:
    return writeOperand(0, readOperand(0));
  case XED_ICLASS_JMP:
    return b.jump(readOperand(0)).getInstruction();
  case XED_ICLASS_CPUID:
    return b
        .create<x86::CPUID>(b.load(inst.target->eax), b.load(inst.target->ecx))
        .getInstruction();
  default:
    return b.emitError() << "cannot lift "
                         << xed_iform_enum_t2str(inst.getIForm());
  }
}

FailureOr<Instruction *>
X86::DecodedInstruction::lift(OpBuilder &builder) const {
  if (builder.getContext() != target->getContext())
    return emitError(loc, "cannot lift into a different context");
  return Lifter(*this, builder).lift();
}
