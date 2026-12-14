//===- X86Lift.cpp - Lift X86 instructions to BIR -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Operands.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

class X86::Lifter {
public:
  Lifter(const DecodedInstruction &inst, OpBuilder &builder)
      : inst(inst), b(inst.loc, builder) {}

  FailureOr<Instruction *> lift();

private:
  Value getStorage(Operands::Storage storage);
  Value readOperand(unsigned index);
  Instruction *writeOperand(unsigned index, Value value);

  const DecodedInstruction &inst;
  ImplicitLocOpBuilder b;
  Operands operands;
};

Value X86::Operands::MemoryOperand::getAddress(OpBuilder &b,
                                               IntegerType addressType) const {
  Value address;
  if (base)
    address = b.load(base);
  if (index) {
    Value offset = b.load(index);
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
  if (offsetType != addressType)
    address = b.zext(addressType, address);
  if (segmentBase)
    address = b.add(b.load(segmentBase), address);
  return address;
}

Value X86::Lifter::getStorage(Operands::Storage storage) {
  if (auto value = dyn_cast<Value>(storage))
    return value;
  auto *mem = cast<Operands::MemoryOperand *>(storage);
  if (!mem->reference) {
    Value address = mem->getAddress(b, inst.target->getLinearAddressType());
    mem->reference = b.deref(mem->elementType, address);
  }
  return mem->reference;
}

Value X86::Lifter::readOperand(unsigned index) {
  auto &operand = operands.inputs[index];
  if (auto *imm = std::get_if<IntegerAttr>(&operand))
    return b.constant(*imm);
  return b.load(getStorage(std::get<Operands::Storage>(operand)));
}

Instruction *X86::Lifter::writeOperand(unsigned index, Value value) {
  return b.store(getStorage(operands.outputs[index]), value);
}

FailureOr<Instruction *> X86::Lifter::lift() {
  if (failed(operands.decode(inst)))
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
  case XED_ICLASS_CPUID: {
    auto leaf = b.load(inst.target->eax);
    auto subleaf = b.load(inst.target->ecx);
    return b.create<x86::CPUID>(leaf, subleaf).getInstruction();
  }
  default:
    return b.emitError() << "cannot lift " << inst.getIFormName();
  }
}

FailureOr<Instruction *>
X86::DecodedInstruction::lift(OpBuilder &builder) const {
  if (builder.getContext() != target->getContext())
    return emitError(loc, "cannot lift into a different context");
  return Lifter(*this, builder).lift();
}
