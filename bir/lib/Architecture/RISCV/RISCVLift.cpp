//===- RISCVLift.cpp - Lift RISC-V instructions to BIR --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "RISCVLift.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Support/MathExtras.h"

using namespace bir;
using namespace bir::riscv;

namespace {
/// Compressed and ordinary instructions share the same operand semantics.
/// Keep address arithmetic at XLEN, even for narrow loads and word operations.
class Lifter : public LifterBase {
public:
  using LifterBase::LifterBase;

  Instruction *lift();

private:
  using LifterBase::imm;
  Value imm() { return imm(inst.immediate); }
  Value lhs() { return x(rs1); }
  Value rhs() { return x(rs2); }
  Value addImmediate() {
    if (!rs1)
      return imm();
    if (!inst.immediate)
      return lhs();
    return b.add(lhs(), imm());
  }
  /// An unused pure computation can be dropped. Use writeX for operations
  /// whose effects survive a discarded result.
  Instruction *write(Value result) {
    if (!rd)
      return b.nop();
    return b.store(arch.getX(rd), result);
  }

  /// All RV64 word operations sign-extend their low 32 bits, including
  /// the unsigned divides, remainders and logical shifts.
  Instruction *writeWord(Value result) { return write(b.sext(word, result)); }

  Instruction *load(Value address, unsigned width, bool signExtend = true) {
    auto value = b.load(b.deref(b.getIntegerType(width), address));
    // A load to x0 can still fault or access a device.
    if (!rd || width == word.getWidth())
      return writeX(value);
    if (signExtend)
      return write(b.sext(word, value));
    return write(b.zext(word, value));
  }

  enum class IndexMode { Unscaled, Scaled, ScaledUW };
  Instruction *indexedLoad(IndexMode mode, unsigned width,
                           bool signExtend = true) {
    // Zilx uses rs2 as the base. The unsigned-word forms zero-extend
    // the index before scaling, independently of load signedness.
    Value index = lhs();
    if (mode == IndexMode::ScaledUW)
      index = b.zext(word, b.trunc(b.getI32Type(), index));
    if (mode != IndexMode::Unscaled && width > 8)
      index = b.shl(index, b.constant(word, llvm::Log2_32(width / 8)));
    return load(b.add(rhs(), index), width, signExtend);
  }
  Instruction *store(unsigned width) {
    IntegerType element = b.getIntegerType(width);
    Value value = rhs();
    if (element != word)
      value = b.trunc(element, value);
    return b.store(b.deref(element, addImmediate()), value);
  }

  Value notBit(Value value) {
    return b.bitXor(value, b.constant(b.getI1Type(), 1));
  }
  Value pcRelative() {
    return b.constant(word, inst.loc.getOffset() + inst.immediate);
  }
  Instruction *trap(ExceptionCode cause) {
    return b.trap(b.constant(b.getI8Type(), static_cast<unsigned>(cause)));
  }
  Instruction *accessCSR();
  Instruction *environmentCall();
  Instruction *branch(Value condition);
  Instruction *jump();
  Instruction *divide(bool isSigned, bool remainder, bool narrow);
};
} // namespace

Instruction *Lifter::accessCSR() {
  Opcode op = inst.opcode;
  unsigned index = inst.immediate & 0xfff;
  Value csr = arch.getCSR(index);
  if (!csr)
    csr = b.create<CSR>(RefType::get(word), b.getI16IntegerAttr(index));
  bool swap = op == Opcode::CSRRW || op == Opcode::CSRRWI;
  // CSRRS/CSRRC suppress the write only for an encoded zero source.
  // A nonzero source register whose contents happen to be zero still writes.
  if (!swap && !rs1)
    return writeX(b.load(csr));
  bool immediate =
      op == Opcode::CSRRWI || op == Opcode::CSRRSI || op == Opcode::CSRRCI;
  Value input = immediate ? imm(rs1) : lhs();
  // CSRRW to x0 suppresses the read, including its side effects.
  if (swap && !rd)
    return b.store(csr, input);
  Instruction *update;
  if (swap)
    update = b.create<CSRSwap>(word, csr, input);
  else if (op == Opcode::CSRRS || op == Opcode::CSRRSI)
    update = b.create<CSRSet>(word, csr, input);
  else
    update = b.create<CSRClear>(word, csr, input);
  return writeX(update->getResult(0));
}

Instruction *Lifter::environmentCall() {
  switch (arch.getPrivilege()) {
  case Privilege::User:
    return trap(ExceptionCode::USER_ECALL);
  case Privilege::Supervisor:
    return trap(ExceptionCode::SUPERVISOR_ECALL);
  case Privilege::VirtualSupervisor:
    return trap(ExceptionCode::VIRTUAL_SUPERVISOR_ECALL);
  case Privilege::Machine:
    return trap(ExceptionCode::MACHINE_ECALL);
  case Privilege::Unknown:
    // The four ECALL causes occupy consecutive slots in the exception table.
    return b.trap(b.add(b.zext(b.getI8Type(), b.unknown(b.getI2Type())),
                        static_cast<unsigned>(ExceptionCode::USER_ECALL)));
  }
  llvm_unreachable("invalid RISC-V privilege");
}

Instruction *Lifter::branch(Value condition) {
  return b.create<scf::If>(condition, [&](OpBuilder &, Location) {
    // A misaligned target traps only on the taken path.
    jump();
  });
}

Instruction *Lifter::jump() {
  bool indirect = inst.opcode == Opcode::JALR;
  bool link = inst.opcode == Opcode::JAL || indirect;
  if (indirect && !rd && (rs1 == 1 || rs1 == 5) && !inst.immediate)
    return b.ret();

  bool compressed = arch.getISA().hasExtension(Extension::Zca);
  bool dynamic = indirect && rs1;
  Value target;
  if (dynamic) {
    target = b.bitAnd(addImmediate(), b.constant(word, -2));
  } else {
    uint64_t dest = indirect ? uint64_t(inst.immediate & ~1)
                             : inst.loc.getOffset() + inst.immediate;
    if (!compressed && (dest & 2))
      return trap(ExceptionCode::MISALIGNED_FETCH);
    target = b.constant(word, dest);
  }

  auto transfer = [&]() -> Instruction * {
    if (!link || !rd)
      return b.jump(target);
    if (rd == 1 || rd == 5)
      return b.call(target);
    // JAL and JALR can also write an arbitrary link register.
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      write(b.constant(word, inst.loc.getOffset() + inst.loc.getLength()));
      b.jump(target);
    });
  };
  if (compressed || !dynamic)
    return transfer();
  Value aligned =
      b.eq(b.bitAnd(target, b.constant(word, 2)), b.constant(word, 0));
  return b.create<scf::If>(
      aligned, [&](OpBuilder &, Location) { transfer(); },
      [&](OpBuilder &, Location) { trap(ExceptionCode::MISALIGNED_FETCH); });
}

Instruction *Lifter::divide(bool isSigned, bool remainder, bool narrow) {
  IntegerType type = narrow ? b.getI32Type() : word;
  Value dividend = lhs(), divisor = rhs();
  if (narrow) {
    dividend = b.trunc(type, dividend);
    divisor = b.trunc(type, divisor);
  }
  Value result = LifterBase::divide(dividend, divisor, isSigned, remainder);
  return narrow ? writeWord(result) : write(result);
}

/// For a runtime element width, counting leading zeros in zero gives SEW.
Value LifterBase::elementWidthMask(Type type) {
  Type element = type;
  if (auto vec = dyn_cast<VectorType>(type))
    element = vec.getElementType();
  if (auto bits = dyn_cast<IntegerType>(element))
    return b.constant(type, bits.getWidth() - 1);
  return b.sub(b.ctlz(b.constant(type, 0)), 1);
}

/// Guard the shared quotient and remainder operations against zero divisors
/// and signed overflow before evaluating them, independently for each lane.
Value LifterBase::divide(Value dividend, Value divisor, bool isSigned,
                         bool remainder) {
  Type type = dividend.getType();
  Value zero = b.constant(type, 0);
  Value minusOne = b.constant(type, -1);
  Value byZero = b.eq(divisor, zero);
  Value exceptional = byZero;
  if (isSigned) {
    Value min;
    if (auto integer = dyn_cast<IntegerType>(type))
      min = b.constant(b.getIntegerAttr(
          integer, APInt::getSignedMinValue(integer.getWidth())));
    else
      min = b.shl(b.constant(type, 1), elementWidthMask(type));
    Value overflow = b.bitAnd(b.eq(dividend, min), b.eq(divisor, minusOne));
    exceptional = b.bitOr(exceptional, overflow);
  }
  Value safe = b.select(exceptional, b.constant(type, 1), divisor);
  // Dividing the minimum signed integer by 1 also yields the specified
  // overflow quotient and a remainder of zero.
  Value result;
  if (remainder)
    result = isSigned ? b.remsi(dividend, safe).getResult()
                      : b.remui(dividend, safe).getResult();
  else
    result = isSigned ? b.divsi(dividend, safe).getResult()
                      : b.divui(dividend, safe).getResult();
  return b.select(byZero, remainder ? dividend : minusOne, result);
}

Instruction *Lifter::lift() {
  auto low = [&](Value value) -> Value {
    return b.trunc(b.getI32Type(), value);
  };
  auto shift = [&]() -> Value {
    return b.bitAnd(rhs(), b.constant(word, word.getWidth() - 1));
  };
  auto wordShift = [&]() -> Value {
    return b.bitAnd(low(rhs()), b.constant(b.getI32Type(), 31));
  };
  auto wordImm = [&]() -> Value {
    return b.constant(b.getI32Type(), inst.immediate);
  };
  switch (inst.opcode) {
  case Opcode::SH1ADD:
  case Opcode::SH2ADD:
  case Opcode::SH3ADD:
  case Opcode::SH1ADD_UW:
  case Opcode::SH2ADD_UW:
  case Opcode::SH3ADD_UW: {
    bool uw = inst.opcode == Opcode::SH1ADD_UW ||
              inst.opcode == Opcode::SH2ADD_UW ||
              inst.opcode == Opcode::SH3ADD_UW;
    unsigned amount = inst.immediate;
    Value value = lhs();
    if (uw)
      value = b.zext(word, low(value));
    return write(b.add(b.shl(value, b.constant(word, amount)), rhs()));
  }
  case Opcode::ADD_UW:
    return write(b.add(b.zext(word, low(lhs())), rhs()));
  case Opcode::SLLI_UW:
    return write(b.shl(b.zext(word, low(lhs())), imm()));
  case Opcode::ANDN:
    return write(b.bitAnd(lhs(), b.bitXor(rhs(), b.constant(word, -1))));
  case Opcode::ORN:
    return write(b.bitOr(lhs(), b.bitXor(rhs(), b.constant(word, -1))));
  case Opcode::XNOR:
    return write(b.bitXor(b.bitXor(lhs(), rhs()), b.constant(word, -1)));
  case Opcode::CLZ:
    return write(b.ctlz(lhs()));
  case Opcode::CTZ:
    return write(b.cttz(lhs()));
  case Opcode::CPOP:
    return write(b.ctpop(lhs()));
  case Opcode::CLZW:
    return writeWord(b.ctlz(low(lhs())));
  case Opcode::CTZW:
    return writeWord(b.cttz(low(lhs())));
  case Opcode::CPOPW:
    return writeWord(b.ctpop(low(lhs())));
  case Opcode::MAX:
    return write(b.maxsi(lhs(), rhs()));
  case Opcode::MAXU:
    return write(b.maxui(lhs(), rhs()));
  case Opcode::MIN:
    return write(b.minsi(lhs(), rhs()));
  case Opcode::MINU:
    return write(b.minui(lhs(), rhs()));
  case Opcode::SEXT_B:
    return write(b.sext(word, b.trunc(b.getI8Type(), lhs())));
  case Opcode::SEXT_H:
    return write(b.sext(word, b.trunc(b.getI16Type(), lhs())));
  case Opcode::ZEXT_H:
    return write(b.zext(word, b.trunc(b.getI16Type(), lhs())));
  case Opcode::ROL:
  case Opcode::ROR:
  case Opcode::RORI: {
    Value value = lhs();
    if (inst.opcode == Opcode::ROL)
      return write(b.fshl(value, value, rhs()));
    return write(
        b.fshr(value, value, inst.opcode == Opcode::RORI ? imm() : rhs()));
  }
  case Opcode::ROLW:
  case Opcode::RORW:
  case Opcode::RORIW: {
    Value value = low(lhs());
    if (inst.opcode == Opcode::ROLW)
      return writeWord(b.fshl(value, value, low(rhs())));
    return writeWord(b.fshr(
        value, value, inst.opcode == Opcode::RORIW ? wordImm() : low(rhs())));
  }
  case Opcode::BEXT:
  case Opcode::BEXTI:
    return write(
        b.bitAnd(b.lshr(lhs(), inst.opcode == Opcode::BEXT ? shift() : imm()),
                 b.constant(word, 1)));
  case Opcode::BSET:
  case Opcode::BSETI:
    return write(
        b.bitOr(lhs(), b.shl(b.constant(word, 1),
                             inst.opcode == Opcode::BSET ? shift() : imm())));
  case Opcode::BINV:
  case Opcode::BINVI:
    return write(
        b.bitXor(lhs(), b.shl(b.constant(word, 1),
                              inst.opcode == Opcode::BINV ? shift() : imm())));
  case Opcode::BCLR:
  case Opcode::BCLRI: {
    Value mask = b.shl(b.constant(word, 1),
                       inst.opcode == Opcode::BCLR ? shift() : imm());
    return write(b.bitAnd(lhs(), b.bitXor(mask, b.constant(word, -1))));
  }
  case Opcode::LUI:
    return write(imm());
  case Opcode::AUIPC:
    return write(pcRelative());
  case Opcode::JAL:
  case Opcode::JALR:
    return jump();
  case Opcode::BEQI:
  case Opcode::BNEI: {
    // Zibi assigns the otherwise redundant zero encoding to -1.
    Value value = b.constant(word, rs2 ? static_cast<int>(rs2) : -1);
    Value equal = b.eq(lhs(), value);
    return branch(inst.opcode == Opcode::BEQI ? equal : notBit(equal));
  }
  case Opcode::BEQ:
    return branch(b.eq(lhs(), rhs()));
  case Opcode::BNE:
    return branch(notBit(b.eq(lhs(), rhs())));
  case Opcode::BLT:
    return branch(b.slt(lhs(), rhs()));
  case Opcode::BGE:
    return branch(notBit(b.slt(lhs(), rhs())));
  case Opcode::BLTU:
    return branch(b.ult(lhs(), rhs()));
  case Opcode::BGEU:
    return branch(notBit(b.ult(lhs(), rhs())));
  case Opcode::LB:
    return load(addImmediate(), 8);
  case Opcode::LH:
    return load(addImmediate(), 16);
  case Opcode::LW:
    return load(addImmediate(), 32);
  case Opcode::LD:
    return load(addImmediate(), 64);
  case Opcode::LBU:
    return load(addImmediate(), 8, false);
  case Opcode::LHU:
    return load(addImmediate(), 16, false);
  case Opcode::LWU:
    return load(addImmediate(), 32, false);
  case Opcode::LXH:
    return indexedLoad(IndexMode::Unscaled, 16);
  case Opcode::LXHU:
    return indexedLoad(IndexMode::Unscaled, 16, false);
  case Opcode::LXW:
    return indexedLoad(IndexMode::Unscaled, 32);
  case Opcode::LXWU:
    return indexedLoad(IndexMode::Unscaled, 32, false);
  case Opcode::LXD:
    return indexedLoad(IndexMode::Unscaled, 64);
  case Opcode::LXSB:
    return indexedLoad(IndexMode::Scaled, 8);
  case Opcode::LXSBU:
    return indexedLoad(IndexMode::Scaled, 8, false);
  case Opcode::LXSH:
    return indexedLoad(IndexMode::Scaled, 16);
  case Opcode::LXSHU:
    return indexedLoad(IndexMode::Scaled, 16, false);
  case Opcode::LXSW:
    return indexedLoad(IndexMode::Scaled, 32);
  case Opcode::LXSWU:
    return indexedLoad(IndexMode::Scaled, 32, false);
  case Opcode::LXSD:
    return indexedLoad(IndexMode::Scaled, 64);
  case Opcode::LXSUWB:
    return indexedLoad(IndexMode::ScaledUW, 8);
  case Opcode::LXSUWBU:
    return indexedLoad(IndexMode::ScaledUW, 8, false);
  case Opcode::LXSUWH:
    return indexedLoad(IndexMode::ScaledUW, 16);
  case Opcode::LXSUWHU:
    return indexedLoad(IndexMode::ScaledUW, 16, false);
  case Opcode::LXSUWW:
    return indexedLoad(IndexMode::ScaledUW, 32);
  case Opcode::LXSUWWU:
    return indexedLoad(IndexMode::ScaledUW, 32, false);
  case Opcode::LXSUWD:
    return indexedLoad(IndexMode::ScaledUW, 64);
  case Opcode::SB:
    return store(8);
  case Opcode::SH:
    return store(16);
  case Opcode::SW:
    return store(32);
  case Opcode::SD:
    return store(64);
  case Opcode::ADD:
    if (!rs1)
      return write(rhs());
    return write(b.add(lhs(), rhs()));
  case Opcode::ADDI:
    return write(addImmediate());
  case Opcode::SUB:
    return write(b.sub(lhs(), rhs()));
  case Opcode::SLT:
    return write(b.zext(word, b.slt(lhs(), rhs())));
  case Opcode::SLTI:
    return write(b.zext(word, b.slt(lhs(), imm())));
  case Opcode::SLTU:
    return write(b.zext(word, b.ult(lhs(), rhs())));
  case Opcode::SLTIU:
    return write(b.zext(word, b.ult(lhs(), imm())));
  case Opcode::AND:
    return write(b.bitAnd(lhs(), rhs()));
  case Opcode::ANDI:
    return write(b.bitAnd(lhs(), imm()));
  case Opcode::OR:
    return write(b.bitOr(lhs(), rhs()));
  case Opcode::ORI:
    return write(b.bitOr(lhs(), imm()));
  case Opcode::XOR:
    return write(b.bitXor(lhs(), rhs()));
  case Opcode::XORI:
    return write(b.bitXor(lhs(), imm()));
  case Opcode::SLL:
    return write(b.shl(lhs(), shift()));
  case Opcode::SLLI:
    return write(b.shl(lhs(), imm()));
  case Opcode::SRL:
    return write(b.lshr(lhs(), shift()));
  case Opcode::SRLI:
    return write(b.lshr(lhs(), imm()));
  case Opcode::SRA:
    return write(b.ashr(lhs(), shift()));
  case Opcode::SRAI:
    return write(b.ashr(lhs(), imm()));
  case Opcode::ADDW:
    return writeWord(b.add(low(lhs()), low(rhs())));
  case Opcode::ADDIW:
    return writeWord(b.add(low(lhs()), wordImm()));
  case Opcode::SUBW:
    return writeWord(b.sub(low(lhs()), low(rhs())));
  case Opcode::SLLW:
    return writeWord(b.shl(low(lhs()), wordShift()));
  case Opcode::SLLIW:
    return writeWord(b.shl(low(lhs()), wordImm()));
  case Opcode::SRLW:
    return writeWord(b.lshr(low(lhs()), wordShift()));
  case Opcode::SRLIW:
    return writeWord(b.lshr(low(lhs()), wordImm()));
  case Opcode::SRAW:
    return writeWord(b.ashr(low(lhs()), wordShift()));
  case Opcode::SRAIW:
    return writeWord(b.ashr(low(lhs()), wordImm()));
  case Opcode::MUL:
    return write(b.mul(lhs(), rhs()));
  case Opcode::MULW:
    return writeWord(b.mul(low(lhs()), low(rhs())));
  case Opcode::MULH:
    return write(b.mulsiExtended(lhs(), rhs())->getResult(1));
  case Opcode::MULHU:
    return write(b.muluiExtended(lhs(), rhs())->getResult(1));
  case Opcode::MULHSU: {
    auto wide = b.getIntegerType(word.getWidth() * 2);
    Value full = b.mul(b.sext(wide, lhs()), b.zext(wide, rhs()));
    return write(
        b.trunc(word, b.lshr(full, b.constant(wide, word.getWidth()))));
  }
  case Opcode::DIV:
  case Opcode::DIVU:
  case Opcode::DIVW:
  case Opcode::DIVUW:
  case Opcode::REM:
  case Opcode::REMU:
  case Opcode::REMW:
  case Opcode::REMUW: {
    Opcode op = inst.opcode;
    bool isSigned = op == Opcode::DIV || op == Opcode::DIVW ||
                    op == Opcode::REM || op == Opcode::REMW;
    bool remainder = op == Opcode::REM || op == Opcode::REMU ||
                     op == Opcode::REMW || op == Opcode::REMUW;
    bool narrow = op == Opcode::DIVW || op == Opcode::DIVUW ||
                  op == Opcode::REMW || op == Opcode::REMUW;
    return divide(isSigned, remainder, narrow);
  }
  case Opcode::CZERO_EQZ:
  case Opcode::CZERO_NEZ: {
    Value zero = b.constant(word, 0);
    Value cond = b.eq(rhs(), zero);
    if (inst.opcode == Opcode::CZERO_EQZ)
      return write(b.select(cond, zero, lhs()));
    return write(b.select(cond, lhs(), zero));
  }
  case Opcode::CSRRW:
  case Opcode::CSRRS:
  case Opcode::CSRRC:
  case Opcode::CSRRWI:
  case Opcode::CSRRSI:
  case Opcode::CSRRCI:
    return accessCSR();
  case Opcode::ECALL:
    return environmentCall();
  case Opcode::EBREAK:
    return trap(ExceptionCode::BREAKPOINT);
  case Opcode::FENCE: {
    unsigned fields = inst.immediate;
    return b.create<Fence>(b.getI8IntegerAttr((fields >> 8) & 15),
                           b.getI8IntegerAttr((fields >> 4) & 15),
                           b.getI8IntegerAttr(fields & 15));
  }
  case Opcode::FENCE_I: {
    auto barrier = b.create<Barrier>();
    barrier.setFetchAttr(b.getUnitAttr());
    return barrier;
  }
  default:
    llvm_unreachable("unexpected RISC-V base opcode");
  }
}

LogicalResult RISCV::lift(ArrayRef<uint8_t> bytes, uint64_t address,
                          OpBuilder &builder, LiftCallback emit) const {
  // A backwards branch can introduce another configuration at a previously
  // decoded address. Collect direct entries before interpreting lane types.
  SmallVector<DecodedInstruction, 0> stream;
  llvm::DenseSet<uint64_t> entries;
  bool vector = !vectorRegisters.empty();
  while (!bytes.empty()) {
    auto inst = decode(bytes, address);
    if (failed(inst))
      return failure();
    if (vector) {
      stream.push_back(*inst);
      switch (inst->opcode) {
      case Opcode::JAL:
      case Opcode::BEQ:
      case Opcode::BNE:
      case Opcode::BLT:
      case Opcode::BGE:
      case Opcode::BLTU:
      case Opcode::BGEU:
      case Opcode::BEQI:
      case Opcode::BNEI:
        entries.insert(address + inst->immediate);
        break;
      case Opcode::JALR:
        if (!inst->rs1)
          entries.insert(inst->immediate & ~1);
        break;
      default:
        break;
      }
    } else {
      auto root = inst->lift(builder);
      if (failed(root) || failed(emit(*root, inst->getMnemonic(), {})))
        return failure();
    }
    auto length = inst->loc.getLength();
    bytes = bytes.drop_front(length);
    address += length;
  }
  VectorType lanes;
  for (const auto &inst : stream) {
    if (entries.contains(inst.loc.getOffset()))
      lanes = {};
    if (builder.getContext() != getContext())
      return emitError(inst.loc, "cannot lift into a different context");
    Instruction *root = inst.liftExtension
                            ? inst.liftExtension(inst, builder, lanes)
                            : Lifter(inst, builder).lift();
    if (!root)
      return failure();
    Instruction *expr = root;
    if (auto store = dyn_cast<StoreOpInterface>(root))
      expr = store.getSource().getOwner();
    if (auto config = dyn_cast_if_present<VectorConfigurationInterface>(expr))
      lanes = cast<VectorType>(config.getVtype());
    else if (!root->hasTrait<OpTrait::DefaultFallThrough>() ||
             llvm::isa<ControlFlowInterface, RegionBranchOpInterface>(root))
      lanes = {};
    if (failed(emit(root, inst.getMnemonic(), {})))
      return failure();
  }
  return success();
}

FailureOr<Instruction *>
RISCV::DecodedInstruction::lift(OpBuilder &builder) const {
  if (builder.getContext() != arch->getContext())
    return emitError(loc, "cannot lift into a different context");
  if (liftExtension)
    return liftExtension(*this, builder, {});
  return Lifter(*this, builder).lift();
}
