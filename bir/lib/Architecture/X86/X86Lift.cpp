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

FailureOr<Instruction *>
X86::DecodedInstruction::lift(OpBuilder &builder) const {
  if (builder.getContext() != target->getContext())
    return emitError(loc, "cannot lift into a different context");

  auto opcode = xed_decoded_inst_get_iclass(&xed);
  switch (opcode) {
  case XED_ICLASS_JMP: {
    Value destination;
    if (auto address = getControlFlow().getTarget()) {
      unsigned width = getBranchTargetWidth();
      destination = Constant::create(builder, loc,
                                     builder.getIntegerType(width), *address);
    } else {
      Value input =
          target->getValue(xed_decoded_inst_get_reg(&xed, XED_OPERAND_REG0));
      if (!input || xed_decoded_inst_number_of_memory_operands(&xed))
        return emitError(loc, "cannot lift jump target");
      destination = Load::create(builder, loc, input);
    }
    return Jump::create(builder, loc, destination).getInstruction();
  }
  case XED_ICLASS_CPUID: {
    Value leaf = Load::create(builder, loc, target->eax);
    Value subleaf = Load::create(builder, loc, target->ecx);
    return x86::CPUID::create(builder, loc, leaf, subleaf).getInstruction();
  }
  case XED_ICLASS_ADD:
  case XED_ICLASS_SUB:
  case XED_ICLASS_CMP:
  case XED_ICLASS_INC:
  case XED_ICLASS_DEC:
  case XED_ICLASS_MOV:
    break;
  default:
    return emitError(loc) << "cannot lift " << getMnemonic();
  }

  if (xed_decoded_inst_number_of_memory_operands(&xed))
    return emitError(loc) << "cannot lift memory operand of " << getMnemonic();

  auto getInput = [&](xed_operand_enum_t operand) {
    return target->getValue(xed_decoded_inst_get_reg(&xed, operand));
  };
  Value dst = getInput(XED_OPERAND_REG0);
  bool newDestination =
      xed_decoded_inst_get_attribute(&xed, XED_ATTRIBUTE_APX_NDD);
  Value lhs = newDestination ? getInput(XED_OPERAND_REG1) : dst;
  if (!dst || !lhs || lhs.getType() != dst.getType())
    return emitError(loc) << "invalid destination for " << getMnemonic();

  Value rhs;
  if (opcode == XED_ICLASS_INC || opcode == XED_ICLASS_DEC) {
    rhs = Constant::create(builder, loc, dst.getType(), 1);
  } else if (xed_decoded_inst_get_immediate_width(&xed)) {
    uint64_t bits = xed_decoded_inst_get_immediate_is_signed(&xed)
                        ? xed_decoded_inst_get_signed_immediate(&xed)
                        : xed_decoded_inst_get_unsigned_immediate(&xed);
    unsigned width = cast<IntegerType>(dst.getType()).getWidth();
    rhs = Constant::create(
        builder, loc,
        builder.getIntegerAttr(dst.getType(), APInt(width, bits)));
  } else {
    Value src = getInput(newDestination ? XED_OPERAND_REG2 : XED_OPERAND_REG1);
    if (!src || src.getType() != dst.getType())
      return emitError(loc) << "invalid source for " << getMnemonic();
    rhs = Load::create(builder, loc, src);
  }

  if (opcode == XED_ICLASS_MOV)
    return Store::create(builder, loc, dst, rhs).getInstruction();

  Value input = Load::create(builder, loc, lhs);
  if (opcode == XED_ICLASS_CMP)
    return Sub::create(builder, loc, input, rhs, getFlags()).getInstruction();

  Value result;
  if (opcode == XED_ICLASS_ADD || opcode == XED_ICLASS_INC)
    result = Add::create(builder, loc, input, rhs, getFlags());
  else
    result = Sub::create(builder, loc, input, rhs, getFlags());
  return Store::create(builder, loc, dst, result).getInstruction();
}
