//===- RISCVLift.h - RISC-V instruction operands ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_RISCV_RISCVLIFT_H
#define BIR_LIB_ARCHITECTURE_RISCV_RISCVLIFT_H

#include "RISCVDecoder.h"
#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/Support/MathExtras.h"

namespace bir::riscv {
/// Base and extension instructions share register access and XLEN arithmetic.
class LifterBase {
public:
  LifterBase(const RISCV::DecodedInstruction &inst, OpBuilder &builder,
             VectorType lanes = {})
      : inst(inst), arch(*inst.arch), b(inst.loc, builder),
        word(b.getIntegerType(arch.getISA().getXLen())), rd(inst.rd),
        rs1(inst.rs1), rs2(inst.rs2), lanes(lanes) {}

protected:
  unsigned field(unsigned high, unsigned low) const {
    return (inst.bits >> low) &
           llvm::maskTrailingOnes<uint32_t>(high - low + 1);
  }
  Value imm(int64_t value) { return b.constant(word, value); }
  Value x(unsigned index) {
    if (!index)
      return imm(0);
    return b.load(arch.getX(index));
  }
  IntegerType pairType() { return b.getIntegerType(2 * word.getWidth()); }
  Value pair(unsigned index) {
    return b.create<RegisterPair>(RefType::get(pairType()), arch.getX(index),
                                  arch.getX(index + 1));
  }
  Value readPair(unsigned index) {
    if (!index)
      return b.constant(pairType(), 0);
    return b.load(pair(index));
  }
  Instruction *writePair(Value value) {
    unsigned first = rd & ~1u;
    if (!first)
      return value.getOwner();
    return b.store(pair(first), value);
  }

  Instruction *writeFP(unsigned index, Value bits);
  Value readFP(unsigned index, unsigned size, bool raw = false,
               bool bf16 = false);

  Value rounding() {
    unsigned mode = field(14, 12);
    auto type = b.getIntegerType(3);
    if (mode == 7)
      return b.trunc(type, b.load(csr(2)));
    return b.constant(type, mode);
  }

  Instruction *transfer(unsigned size, bool store, bool integerPair = false);
  SmallVector<Value, 13> savedRegisters() const;
  Value stackAdjustment(unsigned numRegisters);
  Value saved(unsigned field) const {
    return arch.getX(field < 2 ? 8 + field : 16 + field);
  }
  Instruction *tableJump();
  Value vectorGroup(unsigned base, unsigned count, VectorType row);
  Instruction *moveGroup(unsigned count);
  Instruction *transferGroup(unsigned count, unsigned width, bool store);
  Instruction *transferMask(bool store);
  Value v(unsigned index) { return b.load(arch.getV(index)); }
  Value f(unsigned index) { return b.load(arch.getF(index)); }
  Value csr(unsigned index) { return arch.getCSR(index); }
  Value mask() { return field(25, 25) ? Value() : v(0); }
  Instruction *configureVector(bool immediateAVL, bool registerLayout);
  VectorType vectorType();
  LogicalResult useFloatLanes();
  Value floatScalarRead(unsigned index) {
    return b.load(arch.getInputView(arch.getF(index), vectorType()));
  }
  Value orderedLessEqual(Value lhs, Value rhs) {
    // Both predicates are false for NaNs. Inverting rhs < lhs would
    // accept unordered pairs.
    return b.bitOr(b.lt(lhs, rhs), b.eq(lhs, rhs));
  }
  Value vectorRead(unsigned index) {
    return b.load(arch.getInputView(arch.getV(index), vectorType()));
  }
  Value addImmediateVector(int32_t value) {
    Value lhs = vectorRead(rs2);
    if (value < 0)
      return b.sub(lhs, -value);
    return b.add(lhs, value);
  }
  Value scalarRead(unsigned index, Type type);
  Value vectorMask(unsigned index = 0);
  Value elementWidthMask(Type type);
  Value divide(Value dividend, Value divisor, bool isSigned, bool remainder);
  Value highSignedUnsigned(Value lhs, Value rhs);
  Value carryOut(Value lhs, Value rhs, Value carry, bool subtract);
  Value rotate(Value input, Value count, bool left);
  Instruction *assign(Value place, Value value, bool masked);
  Instruction *writeVector(Value value, bool predicated = true) {
    return assign(arch.getInputView(arch.getV(rd), value.getType()), value,
                  predicated && !field(25, 25));
  }
  template <typename Op>
  Instruction *writeRoundedVector(Op op) {
    op.setDynamicRoundingAttr(b.getUnitAttr());
    return writeVector(op);
  }
  Instruction *writeWithExceptions(Value value) {
    Instruction *store = writeVector(value);
    store->setAttr("riscv.fflags", b.getUnitAttr());
    return store;
  }
  Instruction *vectorMemory(unsigned width, bool store);

  /// Discarding an integer result must preserve the operation's effects.
  Instruction *writeX(Value value) {
    if (!rd)
      return value.getOwner();
    return b.store(arch.getX(rd), value);
  }

  const RISCV::DecodedInstruction &inst;
  const RISCV &arch;
  ImplicitLocOpBuilder b;
  IntegerType word;
  unsigned rd, rs1, rs2;
  VectorType lanes;
};
} // namespace bir::riscv

#endif // BIR_LIB_ARCHITECTURE_RISCV_RISCVLIFT_H
