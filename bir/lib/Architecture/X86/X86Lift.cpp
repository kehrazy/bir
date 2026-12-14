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
  LogicalResult collectAddress();
  Value getAddress();
  Value getStorage(xed_operand_enum_t name);
  Value readOperand(unsigned index);
  Instruction *writeOperand(unsigned index, Value value);

  const DecodedInstruction &inst;
  const xed_decoded_inst_t &xed;
  ImplicitLocOpBuilder b;
  SmallVector<xed_operand_enum_t, 2> inputs;
  SmallVector<xed_operand_enum_t, 1> outputs;

  Value base, index, memory;
  int64_t displacement = 0;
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
    } else if (name == XED_OPERAND_MEM0) {
      if (failed(collectAddress()))
        return failure();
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

/// Validate the address before creating any uses of target values.
LogicalResult X86::Lifter::collectAddress() {
  displacement = xed_decoded_inst_get_memory_displacement(&xed, 0);
  auto baseReg = xed_decoded_inst_get_base_reg(&xed, 0);
  if (baseReg == XED_REG_RIP || baseReg == XED_REG_EIP)
    displacement += inst.loc.getOffset() + inst.loc.getLength();
  else if (baseReg != XED_REG_INVALID) {
    base = inst.target->getValue(baseReg);
    if (!base)
      return b.emitError() << "cannot lift address base "
                           << xed_reg_enum_t2str(baseReg);
  }
  auto indexReg = xed_decoded_inst_get_index_reg(&xed, 0);
  if (indexReg != XED_REG_INVALID) {
    index = inst.target->getValue(indexReg);
    if (!index)
      return b.emitError() << "cannot lift address index "
                           << xed_reg_enum_t2str(indexReg);
  }
  return success();
}

Value X86::Lifter::getAddress() {
  auto offsetType =
      b.getIntegerType(xed_decoded_inst_get_memop_address_width(&xed, 0));
  Value address;
  if (base)
    address = b.load(base);
  if (index) {
    Value offset = b.load(index);
    unsigned scale = xed_decoded_inst_get_scale(&xed, 0);
    if (scale > 1)
      offset = b.mul(offset, scale);
    if (address)
      address = b.add(address, offset);
    else
      address = offset;
  }
  if (!address)
    address = b.constant(offsetType, displacement);
  else if (displacement < 0)
    address = b.sub(address, -displacement);
  else if (displacement > 0)
    address = b.add(address, displacement);

  // Address-size overrides wrap the offset before it is zero-extended.
  auto addressType = inst.target->getLinearAddressType();
  if (offsetType != addressType)
    address = b.zext(addressType, address);
  auto segment = xed_decoded_inst_get_seg_reg(&xed, 0);
  if (Value segmentBase = inst.target->getSegmentBase(segment))
    address = b.add(segmentBase, address);
  return address;
}

Value X86::Lifter::getStorage(xed_operand_enum_t name) {
  if (name != XED_OPERAND_MEM0)
    return inst.target->getValue(xed_decoded_inst_get_reg(&xed, name));

  // A read-modify-write instruction computes its destination only once.
  if (!memory) {
    unsigned width = 8 * xed_decoded_inst_get_memory_operand_length(&xed, 0);
    memory = b.deref(b.getIntegerType(width), getAddress());
  }
  return memory;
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
    return b.constant(inst.getBranchTargetType(),
                      *inst.getControlFlow().getTarget());
  default:
    return b.load(getStorage(name));
  }
}

Instruction *X86::Lifter::writeOperand(unsigned index, Value value) {
  return b.store(getStorage(outputs[index]), value);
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
