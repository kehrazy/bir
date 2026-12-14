//===- X86Lift.cpp - Lift X86 instructions to BIR -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"
#include "llvm/ADT/PointerUnion.h"
#include <variant>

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

namespace {
/// Delay building the reference until all operands have been validated.
struct MemoryOperand {
  IntegerType elementType, offsetType;
  Value segmentBase, base, index;
  unsigned scale;
  int64_t displacement;

  Value reference;

  Value getAddress(OpBuilder &b, IntegerType addressType) const;
};
} // namespace

class X86::Lifter {
public:
  Lifter(const DecodedInstruction &inst, OpBuilder &builder)
      : inst(inst), b(inst.loc, builder) {}

  FailureOr<Instruction *> lift();

private:
  using Storage = llvm::PointerUnion<Value, MemoryOperand *>;

  LogicalResult collectOperands();
  LogicalResult collectMemoryOperand(MemoryOperand &memory, unsigned index);
  Value getStorage(Storage storage);
  Value readOperand(unsigned index);
  Instruction *writeOperand(unsigned index, Value value);

  const DecodedInstruction &inst;
  ImplicitLocOpBuilder b;
  SmallVector<std::variant<Storage, IntegerAttr>, 2> inputs;
  SmallVector<Storage, 1> outputs;
  MemoryOperand memory;
};

/// Number reads and writes independently. A read-modify-write destination
/// occupies both lists. An APX new data destination occupies only the latter.
LogicalResult X86::Lifter::collectOperands() {
  const auto *xed = &inst.xed;
  const auto *instruction = xed_decoded_inst_inst(xed);
  for (unsigned i = 0, e = xed_inst_noperands(instruction); i != e; ++i) {
    const auto *operand = xed_inst_operand(instruction, i);
    if (xed_operand_operand_visibility(operand) == XED_OPVIS_SUPPRESSED)
      continue;

    auto name = xed_operand_name(operand);
    if (name == XED_OPERAND_IMM0) {
      auto type = b.getIntegerType(xed_decoded_inst_get_operand_width(xed));
      uint64_t bits = xed_decoded_inst_get_immediate_is_signed(xed)
                          ? xed_decoded_inst_get_signed_immediate(xed)
                          : xed_decoded_inst_get_unsigned_immediate(xed);
      inputs.emplace_back(b.getIntegerAttr(type, bits));
      continue;
    }
    if (name == XED_OPERAND_RELBR) {
      inputs.emplace_back(inst.getBranchTarget());
      continue;
    }

    Storage storage;
    if (xed_operand_is_register(name)) {
      auto reg = xed_decoded_inst_get_reg(xed, name);
      storage = inst.target->getValue(reg);
      if (!storage)
        return b.emitError()
               << "cannot lift register " << xed_reg_enum_t2str(reg);
    } else if (name == XED_OPERAND_MEM0) {
      if (failed(collectMemoryOperand(memory, 0)))
        return failure();
      storage = &memory;
    } else {
      return b.emitError() << "cannot lift operand " << i << " of "
                           << xed_iform_enum_t2str(inst.getIForm());
    }
    if (xed_operand_read(operand))
      inputs.emplace_back(storage);
    if (xed_operand_written(operand))
      outputs.push_back(storage);
  }
  return success();
}

LogicalResult X86::Lifter::collectMemoryOperand(MemoryOperand &mem,
                                                unsigned index) {
  const auto *xed = &inst.xed;
  unsigned size = xed_decoded_inst_get_memory_operand_length(xed, index);
  if (!size)
    return b.emitError() << "unknown memory operand size for "
                         << xed_iform_enum_t2str(inst.getIForm());
  mem.elementType = b.getIntegerType(8 * size);
  mem.offsetType =
      b.getIntegerType(xed_decoded_inst_get_memop_address_width(xed, index));
  mem.segmentBase =
      inst.target->getSegmentBase(xed_decoded_inst_get_seg_reg(xed, index));
  mem.displacement = xed_decoded_inst_get_memory_displacement(xed, index);
  mem.scale = xed_decoded_inst_get_scale(xed, index);
  auto baseReg = xed_decoded_inst_get_base_reg(xed, index);
  if (baseReg == XED_REG_RIP || baseReg == XED_REG_EIP)
    mem.displacement += inst.loc.getOffset() + inst.loc.getLength();
  else if (baseReg != XED_REG_INVALID) {
    mem.base = inst.target->getValue(baseReg);
    if (!mem.base)
      return b.emitError() << "cannot lift address base "
                           << xed_reg_enum_t2str(baseReg);
  }
  auto indexReg = xed_decoded_inst_get_index_reg(xed, index);
  if (indexReg != XED_REG_INVALID) {
    mem.index = inst.target->getValue(indexReg);
    if (!mem.index)
      return b.emitError() << "cannot lift address index "
                           << xed_reg_enum_t2str(indexReg);
  }
  return success();
}

Value MemoryOperand::getAddress(OpBuilder &b, IntegerType addressType) const {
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
    address = b.add(segmentBase, address);
  return address;
}

Value X86::Lifter::getStorage(Storage storage) {
  if (auto value = dyn_cast<Value>(storage))
    return value;
  auto *mem = cast<MemoryOperand *>(storage);
  if (!mem->reference) {
    Value address = mem->getAddress(b, inst.target->getLinearAddressType());
    mem->reference = b.deref(mem->elementType, address);
  }
  return mem->reference;
}

Value X86::Lifter::readOperand(unsigned index) {
  auto &operand = inputs[index];
  if (auto *imm = std::get_if<IntegerAttr>(&operand))
    return b.constant(*imm);
  return b.load(getStorage(std::get<Storage>(operand)));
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
  case XED_ICLASS_CPUID: {
    auto leaf = b.load(inst.target->eax);
    auto subleaf = b.load(inst.target->ecx);
    return b.create<x86::CPUID>(leaf, subleaf).getInstruction();
  }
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
