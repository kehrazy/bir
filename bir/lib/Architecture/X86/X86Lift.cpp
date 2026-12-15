//===- X86Lift.cpp - Lift X86 instructions to BIR -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
#include "IL/X86Flags.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/InstructionGraphTraits.h"
#include "llvm/ADT/DepthFirstIterator.h"
#include "llvm/ADT/Sequence.h"
#include "llvm/Support/MathExtras.h"
#include <limits>
#include <tuple>

using namespace bir;

Value X86::Operands::MemoryOperand::getAddress(OpBuilder &b,
                                               IntegerType addressType,
                                               Value extraOffset) const {
  Value address;
  if (base)
    address = b.load(base);
  if (index) {
    Value offset = b.load(index);
    // Narrow indices such as the AL table index are unsigned. Extend
    // before scaling and apply address-size wrapping to the sum.
    if (offset.getType() != offsetType)
      offset = b.zext(offsetType, offset);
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

  if (extraOffset) {
    unsigned width = cast<IntegerType>(extraOffset.getType()).getWidth();
    if (width < offsetType.getWidth())
      extraOffset = b.sext(offsetType, extraOffset);
    else if (width > offsetType.getWidth())
      extraOffset = b.trunc(offsetType, extraOffset);
    address = b.add(address, extraOffset);
  }

  // Address-size overrides wrap the offset before it is zero-extended.
  if (offsetType.getWidth() > addressType.getWidth())
    address = b.trunc(addressType, address);
  else if (offsetType != addressType)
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
    Value address = mem->getAddress(b, inst.arch->getLinearAddressType());
    mem->reference = b.deref(mem->elementType, address);
  }
  return mem->reference;
}

/// XED puts the port number first in both directions. Turn it into the
/// source or destination reference before handling the transfer as a move.
Instruction *X86::Lifter::liftPortTransfer(bool input) {
  auto data = input ? operands.outputs[0]
                    : std::get<Operands::Storage>(operands.inputs[1]);
  Type element = operands.memory.elementType;
  if (!element)
    element = cast<Value>(data).getType();
  Value port = b.create<x86::Port>(RefType::get(element), readOperand(0));
  if (input) {
    operands.inputs[0] = Operands::Storage(port);
  } else {
    operands.inputs.erase(operands.inputs.begin());
    operands.outputs.push_back(port);
  }
  if (operands.memory.elementType)
    return liftString(StringKind::Transfer);
  return liftMove();
}

/// Evaluate each address before updating its index. REP repeats this
/// transfer in program order, including when source and destination overlap.
Instruction *X86::Lifter::liftString(StringKind kind) {
  Value count = operands.counter;
  auto advance = [&]() -> Instruction * {
    Value flags = b.load(inst.arch->rflags);
    auto readsDF = x86::FlagsAttr::get(
        b.getContext(), {b.getAttr<x86::DFAttr>()}, {}, {}, false);
    Value direction = b.bitAnd(
        flags, b.constant(flags.getType(), 1 << x86::DFAttr::getBitPosition()),
        readsDF);
    Value forward = b.eq(direction, b.constant(flags.getType(), 0));
    auto &memory = operands.memory;
    int64_t bytes = cast<IntegerType>(memory.elementType).getWidth() / 8;
    Value step = b.select(forward, b.constant(memory.offsetType, bytes),
                          b.constant(memory.offsetType, -bytes));
    SmallVector<Value, 4> destinations, sources;
    if (kind == StringKind::Transfer) {
      destinations.push_back(getStorage(operands.outputs.front()));
      sources.push_back(readOperand(0));
    }
    for (Value index : {memory.base, operands.secondMemory.base}) {
      if (!index)
        continue;
      destinations.push_back(index);
      sources.push_back(b.add(b.load(index), step));
    }
    if (count) {
      destinations.push_back(count);
      sources.push_back(b.sub(b.load(count), 1));
    }
    return b.parallelStore(destinations, sources);
  };
  auto nonzero = [&]() {
    return b.ult(b.constant(count.getType(), 0), b.load(count));
  };
  if (kind == StringKind::Transfer) {
    if (!count)
      return advance();
    return b.create<scf::While>(
        [&](OpBuilder &, Location) { b.create<scf::Condition>(nonzero()); },
        [&](OpBuilder &, Location) { advance(); });
  }

  auto compare = [&]() -> Value {
    // Inside the loop each executed comparison writes its flags
    // unconditionally. The entry guard accounts for a zero trip count.
    auto flags = inst.getFlags();
    auto writes =
        x86::FlagsAttr::get(b.getContext(), {}, flags.getWrittenFlags(),
                            flags.getUndefinedFlags(), false);
    return b.sub(readOperand(0), readOperand(1), writes);
  };
  if (kind == StringKind::Compare)
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      compare();
      advance();
    });

  // The first comparison ignores incoming ZF. Test its result before
  // advancing either address. On the final iteration the loop exits
  // directly from the before region, so perform that last advance here.
  return b.create<scf::If>(nonzero(), [&](OpBuilder &, Location) {
    b.create<scf::While>(
        [&](OpBuilder &, Location) {
          Value diff = compare();
          Value matches = b.eq(diff, b.constant(diff.getType(), 0));
          if (kind == StringKind::RepeatNotEqual)
            matches = b.bitXor(matches, b.constant(b.getI1Type(), 1));
          Value more = b.ult(b.constant(count.getType(), 1), b.load(count));
          b.create<scf::Condition>(b.bitAnd(matches, more));
        },
        [&](OpBuilder &, Location) { advance(); });
    advance();
  });
}

Value X86::Lifter::getStackSlot(Value offset) {
  IntegerType linear = inst.arch->getLinearAddressType();
  if (offset.getType() != linear)
    offset = b.zext(linear, offset);
  if (Value base = inst.arch->ssbase)
    offset = b.add(b.load(base), offset);
  return b.deref(operands.stackType, offset);
}

void X86::Lifter::push(Value value) {
  Value sp = inst.arch->getStackPointer();
  Value next = b.sub(b.load(sp), operands.stackType.getWidth() / 8);
  b.store(getStackSlot(next), value);
  b.store(sp, next);
}

/// ENTER and LEAVE transfer a frame register at operand size even when
/// the stack address wraps at a different width.
Value X86::Lifter::getFrameRegister() {
  if (operands.stackType == b.getI16Type())
    return inst.arch->bp;
  if (operands.stackType == b.getI32Type())
    return inst.arch->ebp;
  return inst.arch->rbp;
}

Instruction *X86::Lifter::liftEnter() {
  unsigned level = *operands.getControlByte() & 31;
  unsigned allocation =
      std::get<IntegerAttr>(operands.inputs.front()).getValue().getZExtValue();
  unsigned size = operands.stackType.getWidth() / 8;
  return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
    Value sp = inst.arch->getStackPointer();
    Value fp = getFrameRegister();
    Value top = b.load(sp);
    Value start = b.sub(top, size);
    b.store(getStackSlot(start), b.load(fp));

    Value frame = start;
    unsigned stackBits = cast<IntegerType>(sp.getType()).getWidth();
    if (operands.stackType.getWidth() < stackBits)
      frame = b.trunc(operands.stackType, frame);
    else if (operands.stackType.getWidth() > stackBits) {
      // A 32-bit push on a 16-bit stack changes only the low half of ESP.
      Value upper = b.bitAnd(b.load(inst.arch->esp),
                             b.constant(operands.stackType, -65536));
      frame = b.bitOr(upper, b.zext(operands.stackType, start));
    }

    // Build the display from the previous frame, in push order. Keep
    // SP unchanged until all references to the original top are consumed.
    if (level > 1) {
      Value base = b.load(inst.arch->getFramePointer());
      for (unsigned i = 1; i < level; ++i) {
        Value source = getStackSlot(b.sub(base, i * size));
        Value slot = getStackSlot(b.sub(top, (i + 1) * size));
        b.store(slot, b.load(source));
      }
    }
    if (level)
      b.store(getStackSlot(b.sub(top, (level + 1) * size)), frame);
    b.store(fp, frame);
    b.store(sp, b.sub(top, (level + 1) * size + allocation));
  });
}

/// The load observes the incoming stack pointer. Evaluate both sources
/// before updating SP so that re-parsing the tree cannot move the load
/// to the next stack slot. POP SP gives the popped value precedence.
Instruction *X86::Lifter::liftPop(bool leave) {
  Value sp = inst.arch->getStackPointer();
  Value offset = b.load(leave ? inst.arch->getFramePointer() : sp);
  Value value = b.load(getStackSlot(offset));
  Value dest =
      leave ? getFrameRegister() : getStorage(operands.outputs.front());
  if (dest == sp)
    return b.store(dest, value);
  Value next = b.add(offset, operands.stackType.getWidth() / 8);
  return b.parallelStore({sp, dest}, {next, value});
}

Instruction *X86::Lifter::liftStackTransfer() {
  return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
    switch (inst.getIClass()) {
    case XED_ICLASS_PUSHF:
    case XED_ICLASS_PUSHFD:
    case XED_ICLASS_PUSHFQ: {
      // Only the stack image clears RF and VM. The live flags stay intact.
      Value image = b.load(inst.arch->rflags);
      if (operands.stackType != image.getType())
        image = b.trunc(operands.stackType, image);
      auto flags = inst.getFlags();
      int64_t mask = 2; // The fixed one bit.
      for (Attribute flag : flags.getReadFlags()) {
        int64_t bits = isa<x86::IOPLAttr>(flag) ? 3 : 1;
        mask |= bits << x86::FlagsAttr::getRFlagsBit(flag);
      }
      push(b.bitAnd(image, b.constant(operands.stackType, mask), flags));
      return;
    }
    case XED_ICLASS_PUSH:
    case XED_ICLASS_PUSHP:
      push(readOperand(0));
      return;
    case XED_ICLASS_PUSHA:
    case XED_ICLASS_PUSHAD:
    case XED_ICLASS_PUSH2:
    case XED_ICLASS_PUSH2P:
    case XED_ICLASS_POPA:
    case XED_ICLASS_POPAD:
    case XED_ICLASS_POP2:
    case XED_ICLASS_POP2P: {
      // Base every slot on the original stack pointer. PUSHA saves the
      // pre-instruction SP in the fifth slot, which POPA skips.
      Value sp = inst.arch->getStackPointer();
      Value offset = b.load(sp);
      unsigned size = operands.stackType.getWidth() / 8;
      if (operands.outputs.empty()) {
        Value next;
        for (unsigned i = 0; i < operands.inputs.size(); ++i) {
          next = b.sub(offset, (i + 1) * size);
          b.store(getStackSlot(next), readOperand(i));
        }
        b.store(sp, next);
      } else {
        bool restoreAll = inst.getIClass() == XED_ICLASS_POPA ||
                          inst.getIClass() == XED_ICLASS_POPAD;
        unsigned slots = 0;
        for (unsigned i = 0, n = operands.outputs.size(); i < n; ++i) {
          if (restoreAll && i == 3)
            ++slots;
          Value address = slots ? Value(b.add(offset, slots * size)) : offset;
          writeOperand(restoreAll ? n - 1 - i : i,
                       b.load(getStackSlot(address)));
          ++slots;
        }
        b.store(sp, b.add(offset, slots * size));
      }
      return;
    }
    default:
      llvm_unreachable("unexpected stack transfer");
    }
  });
}

Instruction *X86::Lifter::liftMultiply() {
  // Both the stores and later flag consumers refer to this product. Build
  // it in their common scope, before entering the writeback region.
  Value lhs = readOperand(0), rhs = readOperand(1);
  Instruction *product;
  if (inst.getIClass() == XED_ICLASS_IMUL)
    product = b.mulsiExtended(lhs, rhs, inst.getFlags());
  else
    product = b.muluiExtended(lhs, rhs, inst.getFlags());
  if (operands.outputs.size() == 1) {
    Value low = product->getResult(0);
    if (low.getType() != b.getI8Type())
      return writeOperand(0, low);
    // A byte multiply writes both halves to AX.
    Value high = b.zext(b.getI16Type(), product->getResult(1));
    Value shifted = b.shl(high, b.constant(b.getI16Type(), 8));
    return writeOperand(0, b.bitOr(shifted, b.zext(b.getI16Type(), low)));
  }

  return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
    // MULX lists the high destination first. It wins when the two
    // destination operands name the same register.
    unsigned low = inst.getIClass() == XED_ICLASS_MULX ? 1 : 0;
    writeOperand(low, product->getResult(0));
    writeOperand(1 - low, product->getResult(1));
  });
}

Value X86::Lifter::join(Value high, Value low) {
  unsigned width = cast<IntegerType>(low.getType()).getWidth();
  auto pair = b.getIntegerType(2 * width);
  Value shifted = b.shl(b.zext(pair, high), b.constant(pair, width));
  return b.bitOr(shifted, b.zext(pair, low));
}

FailureOr<Instruction *>
X86::Lifter::liftCompareAdd(FlagConditionAttrInterface predicate) {
  Value dst = getStorage(operands.outputs[0]);
  Value src = getStorage(operands.outputs[1]);
  Value old = readOperand(0);
  auto compare = b.sub(old, readOperand(1), inst.getFlags());
  auto condition = x86::buildArithmeticCondition(b, compare, predicate);
  if (failed(condition))
    return b.emitError("cannot resolve condition for ") << inst.getIFormName();

  // Both paths write memory and return its original value to the register.
  // The comparison supplies the outgoing flags even when the add executes.
  Value sum = b.add(old, readOperand(2));
  Value next = b.select(*condition, sum, old);
  auto update = b.parallelStore({dst, src}, {next, old});
  update->setAttr("x86.ordering", operands.ordering);
  return update.getInstruction();
}

Instruction *X86::Lifter::liftCompareExchange(bool pair) {
  Value dst = getStorage(operands.outputs[0]);
  Value old = readOperand(0);
  // The implicit comparison and replacement pairs are each high half first.
  Value expected = pair ? join(readOperand(1), readOperand(2)) : readOperand(2);
  Value replacement =
      pair ? join(readOperand(3), readOperand(4)) : readOperand(1);
  Value difference = b.sub(expected, old, inst.getFlags());
  Value equal = b.eq(difference, b.constant(old.getType(), 0));
  auto update = b.create<scf::If>(
      equal, [&](OpBuilder &, Location) { b.store(dst, replacement); },
      [&](OpBuilder &, Location) {
        // A failed memory comparison still writes the old value back.
        // Evaluate the address before replacing any accumulator registers.
        Value first = getStorage(operands.outputs[1]);
        if (!pair) {
          if (isa<RefType>(dst.getType()))
            b.parallelStore({dst, first}, {old, old});
          else
            b.store(first, old);
          return;
        }
        Value second = getStorage(operands.outputs[2]);
        auto half = cast<IntegerType>(first.getType());
        Value high = b.lshr(old, b.constant(old.getType(), half.getWidth()));
        b.parallelStore({dst, first, second},
                        {old, b.trunc(half, high), b.trunc(half, old)});
      });
  if (operands.ordering)
    update->setAttr("x86.ordering", operands.ordering);
  return update.getInstruction();
}

Instruction *X86::Lifter::liftDivide(bool isSigned) {
  Value divisor = readOperand(0);
  auto type = cast<IntegerType>(divisor.getType());
  unsigned width = type.getWidth();
  auto pair = b.getIntegerType(2 * width);
  // The byte form reads AX directly. Wider dividends are split between
  // two registers, with the low half first in the decoded operands.
  Value dividend = readOperand(1);
  if (width != 8)
    dividend = join(readOperand(2), dividend);

  // The signed 2N-bit minimum divided by -1 overflows even at twice the
  // destination width. Compute in one extra bit so the range test below
  // handles that case without ever executing an undefined division.
  auto wide = isSigned ? b.getIntegerType(2 * width + 1) : pair;
  auto extend = [&](Value x) -> Value {
    if (isSigned)
      return b.sext(wide, x);
    return b.zext(wide, x);
  };
  if (isSigned)
    dividend = extend(dividend);
  Value zero = b.eq(divisor, b.constant(type, 0));
  Value rhs = extend(divisor);
  auto divideError = [&](OpBuilder &, Location) {
    b.trap(b.constant(b.getI8Type(), 0));
  };
  return b.create<scf::If>(zero, divideError, [&](OpBuilder &, Location) {
    Value quotient = isSigned ? Value(b.divsi(dividend, rhs))
                              : Value(b.divui(dividend, rhs));
    Value low = b.trunc(type, quotient);
    Value fits = b.eq(extend(low), quotient);
    b.create<scf::If>(
        fits,
        [&](OpBuilder &, Location) {
          Value rem = isSigned ? Value(b.remsi(dividend, rhs))
                               : Value(b.remui(dividend, rhs));
          Value high = b.trunc(type, rem);
          if (width == 8) {
            writeOperand(0, join(high, low));
            return;
          }
          writeOperand(0, low);
          writeOperand(1, high);
        },
        divideError);
  });
}

static bool isBFloat(Type type) {
  auto fp = dyn_cast_if_present<FloatType>(getLiteralType(type));
  return fp && fp.getFormat() == APFloat::S_BFloat;
}

Value X86::Lifter::getRoundingMode() {
  if (operands.x87)
    return b.trunc(b.getI2Type(), b.lshr(b.load(inst.arch->fcw),
                                         b.constant(b.getI16Type(), 10)));
  // Neither AMD 3DNow arithmetic nor AVX10.2 BF16 consults MXCSR.
  if (operands.threeDNow ||
      (operands.vectorType && isBFloat(operands.vectorType)))
    return {};
  if (operands.roundingMode)
    return b.constant(operands.roundingMode);
  Value mxcsr = b.load(inst.arch->mxcsr);
  return b.trunc(b.getI2Type(), b.lshr(mxcsr, b.constant(b.getI32Type(), 13)));
}

void X86::Lifter::setFlushToZeroEnvironment(Value result) {
  result.getOwner()->setAttr("x86.denormals",
                             b.getAttr<x86::PreserveSignAttr>());
  result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
}

void X86::Lifter::setFloatEnvironment(Value result) {
  if (isBFloat(result.getType()) || operands.threeDNow)
    setFlushToZeroEnvironment(result);
  else if (operands.suppressExceptions)
    result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
}

Instruction *X86::Lifter::liftEstimate(EstimateKind kind, Attribute accuracy) {
  // XED omits MXCSR on instructions with fixed floating-point behavior.
  // Reinterpret those bit vectors before reading a possibly masked source.
  VectorType type = operands.vectorType;
  if (isBitsLike(type)) {
    auto fp = FloatType::get(
        b.getContext(), cast<IntegerType>(type.getElementType()).getWidth());
    operands.vectorType = b.getVectorType(type.getShape(), fp);
    operands.setVectorMemoryType(b);
  }
  Value input = readOperand(operands.inputs.size() - 1);
  Value result;
  switch (kind) {
  case EstimateKind::Rcp:
    result = b.div(1.0, input);
    break;
  case EstimateKind::Rsqrt:
    result = b.rsqrt(input);
    break;
  case EstimateKind::Exp2:
    result = b.exp2(input);
    break;
  }
  result.getOwner()->setAttr("x86.accuracy", accuracy);
  if (isa<x86::SSEEstimateAttr>(accuracy))
    setFlushToZeroEnvironment(result);
  else if (isa<x86::Estimate14Attr>(accuracy))
    result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  else
    result.getOwner()->setAttr("x86.denormals",
                               b.getAttr<x86::PreserveSignAttr>());
  return writeFloatResult(result);
}

Instruction *X86::Lifter::lift3DNowEstimate(bool squareRoot) {
  // PFRSQRT computes on the magnitude and copies the original sign,
  // including for negative zero. Only the low source element participates.
  Value input = splatElement(readOperand(1), 0);
  auto bits = getIntSameWidth(input.getType());
  Value raw = b.bitcast(bits, input);
  Value estimate;
  if (squareRoot) {
    Value magnitude = b.bitAnd(raw, b.constant(bits, 0x7fffffff));
    estimate = b.rsqrt(b.bitcast(input.getType(), magnitude));
  } else {
    estimate = b.div(1.0, input);
  }
  estimate.getOwner()->setAttr("x86.accuracy",
                               b.getAttr<x86::AMDEstimateAttr>());
  setFloatEnvironment(estimate);
  Value result = saturate3DNow(estimate);
  if (squareRoot)
    result = b.bitOr(result, b.bitAnd(raw, b.constant(bits, 0x80000000)));
  return writeOperand(0, result);
}

Instruction *X86::Lifter::lift3DNowIteration(bool squareRoot) {
  // The first step computes the Newton correction from the original
  // input and an estimate (its square for PFRSQIT1). PFRCPIT2 multiplies
  // this correction by the saved estimate in either sequence.
  Value x = readOperand(0), y = readOperand(1);
  auto type = operands.vectorType;
  auto bits = getIntSameWidth(type);
  auto magnitude = [&](Value value) -> Value {
    if (!squareRoot)
      return value;
    return b.bitcast(
        type, b.bitAnd(b.bitcast(bits, value), b.constant(bits, 0x7fffffff)));
  };
  Value factor = b.fma(negate(magnitude(x)), magnitude(y),
                       b.constant(type, squareRoot ? 3.0 : 2.0));
  setFloatEnvironment(factor);
  if (squareRoot) {
    factor = b.mul(factor, 0.5);
    setFloatEnvironment(factor);
  }

  // The numerical range tables specify signed zero for either zero
  // operand, with the sign of the product. Subnormals count as zeros.
  auto zero = [&](Value input) {
    return b.isFPClass(input, llvm::fcZero | llvm::fcSubnormal);
  };
  Value sign = b.bitXor(b.bitcast(bits, x), b.bitcast(bits, y));
  Value signedZero =
      b.bitcast(type, b.bitAnd(sign, b.constant(bits, 0x80000000)));
  return writeOperand(0,
                      b.select(b.bitOr(zero(x), zero(y)), signedZero, factor));
}

Instruction *X86::Lifter::liftRound(RoundKind kind) {
  unsigned control = *operands.getControlByte();
  unsigned scale = kind == RoundKind::Integral ? 0 : control >> 4;
  Value input = readOperand(operands.inputs.size() - 2);
  auto type = operands.vectorType;
  Value original = input;
  Value mode;
  if (!isBFloat(type))
    mode = (control & 4) ? getRoundingMode()
                         : b.constant(b.getI2Type(), control & 3).getResult();

  Value factor;
  if (scale) {
    // Scale by 2^M before rounding, without overflowing a finite input.
    // The top M exponent bins have no fractional bits left at that scale.
    // Leave them, infinities and NaNs at their original magnitude.
    auto fp = cast<FloatType>(type.getElementType());
    const auto &semantics = fp.getFloatSemantics();
    unsigned fractionBits = APFloat::semanticsPrecision(semantics) - 1;
    uint64_t limit =
        APFloat::getInf(semantics).bitcastToAPInt().getZExtValue() -
        (uint64_t(scale) << fractionBits);
    auto bits =
        b.getVectorType(type.getShape(), b.getIntegerType(fp.getWidth()));
    uint64_t sign = uint64_t(1) << (fp.getWidth() - 1);
    Value magnitude =
        b.bitAnd(b.bitcast(bits, input), b.constant(bits, sign - 1));
    Value small = b.ult(magnitude, b.constant(bits, limit));
    factor = b.select(small, b.constant(type, double(1u << scale)),
                      b.constant(type, 1.0));
    input = b.mul(input, factor);
    setFloatEnvironment(input);
  }
  Value rounded = (control & 8) && !isBFloat(type)
                      ? Value(b.nearbyint(input, mode))
                      : Value(b.rint(input, mode));
  if (scale) {
    setFloatEnvironment(rounded);
    rounded = b.div(rounded, factor);
  }
  if (kind != RoundKind::Reduce)
    return writeFloatResult(rounded);

  // REDUCE subtracts the scaled integral part under the same rounding
  // control. Substitute (+0) - (-0) for infinities to produce +0 in every
  // rounding mode without raising invalid.
  setFloatEnvironment(rounded);
  Value infinite = b.isFPClass(original, llvm::fcInf);
  Value difference =
      b.sub(b.select(infinite, b.constant(type, 0.0), original),
            b.select(infinite, b.constant(type, -0.0), rounded), mode);
  if ((control & 8) && !isBFloat(type))
    difference.getOwner()->setAttr("x86.suppress_precision", b.getUnitAttr());
  return writeFloatResult(difference);
}

/// Apply the floating-point environment to the computation before merging
/// inactive lanes. A masked-off subnormal must survive an ordinary merge.
Instruction *X86::Lifter::writeFloatResult(Value result, Value previous) {
  setFloatEnvironment(result);
  if (operands.threeDNow)
    result = saturate3DNow(result);
  return writeOperand(0, result, previous);
}

Value X86::Lifter::saturate3DNow(Value result) {
  // AMD saturates overflowing finite results to the largest finite value
  // of the same sign. The adjacent binary32 encoding below infinity is
  // exactly that value for either sign.
  auto bits = b.getVectorType({2}, b.getI32Type());
  Value overflow = b.isFPClass(result, llvm::fcInf);
  return b.sub(b.bitcast(bits, result), b.zext(bits, overflow));
}

Value X86::Lifter::getMask() {
  if (!mask) {
    unsigned lanes = operands.vectorType.getShape().front();
    maskBits = b.load(operands.mask);
    if (lanes < cast<IntegerType>(maskBits.getType()).getWidth())
      maskBits = b.trunc(b.getIntegerType(lanes), maskBits);
    mask = b.bitcast(getMaskType(operands.vectorType), maskBits);
  }
  return mask;
}

Value X86::Lifter::getPassThru(Value dest) {
  if (operands.zeroing)
    return b.constant(operands.vectorType, 0);
  if (operands.maskAsControl)
    return readOperand(0);
  return readVector(dest, operands.vectorType);
}

static unsigned getElementWidth(VectorType type) {
  if (auto fp = dyn_cast<FloatType>(type.getElementType()))
    return fp.getWidth();
  return cast<IntegerType>(type.getElementType()).getWidth();
}

Value X86::Lifter::readVector(Value source, VectorType type) {
  Value bits;
  if (operands.upperSource == source) {
    if (!upperBits)
      upperBits = b.load(source);
    bits = upperBits;
  } else {
    bits = b.load(source);
  }
  if (!haveSameBitWidth(type, bits.getType()))
    bits = b.trunc(
        b.getIntegerType(getElementWidth(type) * type.getShape().front()),
        bits);
  return b.bitcast(type, bits);
}

Value X86::Lifter::mergeUpperLanes(Value value, Type destType) {
  VectorType type = operands.vectorType;
  unsigned lanes =
      cast<IntegerType>(destType).getWidth() / getElementWidth(type);
  VectorType fullType = b.getVectorType({lanes}, type.getElementType());
  Value upper;
  if (operands.upperSource)
    upper = readVector(operands.upperSource, fullType);
  else
    upper = b.constant(fullType, 0);
  unsigned count = type.getShape().front();
  SmallVector<int64_t, 8> indices;
  for (unsigned i = 0; i < lanes; ++i)
    indices.push_back(i < count ? i : count + i);
  return b.create<vector::Shuffle>(value, upper, indices);
}

Value X86::Lifter::readOperand(unsigned index, VectorType type) {
  auto &operand = operands.inputs[index];
  if (auto *imm = std::get_if<IntegerAttr>(&operand))
    return b.constant(*imm);
  auto storage = std::get<Operands::Storage>(operand);
  if (!type)
    type = operands.vectorType;
  else if (auto *mem = dyn_cast<Operands::MemoryOperand *>(storage))
    mem->elementType = type;
  Value source = getStorage(storage);
  if (!type) {
    Value value = b.load(source);
    if (operands.maskType && value.getType() != operands.maskType)
      value = b.trunc(operands.maskType, value);
    return value;
  }
  auto ref = dyn_cast<RefType>(source.getType());
  if (!ref)
    return readVector(source, type);

  Value value;
  if (operands.memory.masked) {
    Value active = getMask();
    if (operands.broadcast) {
      // The scalar is fetched once, and only if a lane uses it.
      Value any = b.ult(b.constant(maskBits.getType(), 0), maskBits);
      active = b.bitcast(getMaskType(ref.getElementType()), any);
    }
    value = b.create<vector::MaskedLoad>(source, active,
                                         b.constant(ref.getElementType(), 0));
  } else {
    value = b.load(source);
  }
  if (operands.broadcast)
    return b.create<vector::Broadcast>(type, value);
  return value;
}

Instruction *X86::Lifter::writeOperand(unsigned index, Value value,
                                       Value previous) {
  Value dest = getStorage(operands.outputs[index]);
  if (!operands.vectorType) {
    Type type = getElementTypeOrSelf(dest.getType());
    if (operands.maskType && value.getType() != type)
      value = b.zext(type, value);
    auto store = b.store(dest, value);
    if (operands.ordering && isa<RefType>(dest.getType()))
      store->setAttr("x86.ordering", operands.ordering);
    return store;
  }
  if (isa<RefType>(dest.getType())) {
    if (operands.mask)
      return b.create<vector::MaskedStore>(dest, getMask(), value);
    return b.store(dest, value);
  }
  return b.store(dest, getVectorWriteback(dest, value, previous));
}

/// Compute the full register value before committing any side effects.
Value X86::Lifter::getVectorWriteback(Value dest, Value value, Value previous) {
  if (operands.mask) {
    if (!previous || operands.zeroing)
      previous = getPassThru(dest);
    value = b.select(getMask(), value, previous);
  }
  if (operands.scalar)
    value = mergeUpperLanes(value, dest.getType());
  // Narrowing conversions can produce less than one physical register.
  // Writemasking applies only to the converted elements.
  if (!haveSameBitWidth(dest.getType(), value.getType())) {
    VectorType type = cast<VectorType>(value.getType());
    auto bits =
        b.getIntegerType(type.getShape().front() * getElementWidth(type));
    return b.zext(dest.getType(), b.bitcast(bits, value));
  }
  return b.bitcast(dest.getType(), value);
}

Value X86::Lifter::convert(Value input, Type result, Conversion kind) {
  if (isBitsLike(result)) {
    switch (kind) {
    case Conversion::Signed:
      return b.fptosi(result, input, getRoundingMode());
    case Conversion::Unsigned:
      return b.fptoui(result, input, getRoundingMode());
    case Conversion::TruncSigned:
      return b.fptosi(result, input);
    case Conversion::TruncUnsigned:
      return b.fptoui(result, input);
    case Conversion::SatSigned:
    case Conversion::SatUnsigned:
    case Conversion::SatTruncSigned:
    case Conversion::SatTruncUnsigned: {
      Value mode;
      if (kind == Conversion::SatSigned || kind == Conversion::SatUnsigned) {
        // BF16 always uses round-to-nearest. An absent cast mode means
        // truncation, so spell the fixed direction explicitly.
        if (isBFloat(input.getType()))
          mode = b.constant(b.getI2Type(), 0);
        else
          mode = getRoundingMode();
      }
      Value value;
      if (kind == Conversion::SatTruncSigned || kind == Conversion::SatSigned)
        value = b.fptosiSat(result, input, mode);
      else
        value = b.fptouiSat(result, input, mode);
      if (operands.suppressExceptions || isBFloat(input.getType()))
        value.getOwner()->setAttr("x86.sae", b.getUnitAttr());
      return value;
    }
    }
    llvm_unreachable("unknown conversion");
  }

  Type source = input.getType();
  if (isFloatLike(source)) {
    if (getFloatWidth(source) < getFloatWidth(result))
      return b.extf(result, input);
    if (auto imm = operands.getControlByte(); imm && !(*imm & 4))
      return b.truncf(result, input, b.constant(b.getI2Type(), *imm & 3));
    return b.truncf(result, input, getRoundingMode());
  }

  // Widening integer conversions (i32 to f64) are exact.
  Value mode;
  if (cast<IntegerType>(getLiteralType(source)).getWidth() >=
      getFloatWidth(result))
    mode = getRoundingMode();
  if (kind == Conversion::Unsigned)
    return b.uitofp(result, input, mode);
  return b.sitofp(result, input, mode);
}

Instruction *X86::Lifter::liftScalarToInteger(FloatType from, Conversion kind) {
  Value low = readOperand(0, b.getVectorType({1}, from));
  Value dest = getStorage(operands.outputs.front());
  return b.store(dest, convert(b.bitcast(from, low), dest.getType(), kind));
}

Instruction *X86::Lifter::liftIntegerToScalar(FloatType to, Conversion kind) {
  // The GPR width is independent of the result precision.
  if (auto vec = dyn_cast_if_present<VectorType>(operands.memory.elementType))
    operands.memory.elementType =
        b.getIntegerType(getElementWidth(vec) * vec.getShape().front());
  Value input =
      b.load(getStorage(std::get<Operands::Storage>(operands.inputs.back())));
  operands.scalar = true;
  if (!operands.upperSource)
    operands.upperSource = getStorage(operands.outputs.front());
  operands.vectorType = b.getVectorType({1}, to);
  return writeOperand(0,
                      b.bitcast(operands.vectorType, convert(input, to, kind)));
}

Instruction *X86::Lifter::liftScalarConversion(FloatType from, FloatType to) {
  operands.scalar = true;
  if (!operands.upperSource)
    operands.upperSource = getStorage(operands.outputs.front());
  Value input =
      readOperand(operands.inputs.size() - 1, b.getVectorType({1}, from));
  operands.vectorType = b.getVectorType({1}, to);
  return writeOperand(0,
                      convert(input, operands.vectorType, Conversion::Signed));
}

/// AVX-NE-CONVERT either broadcasts one memory element or reads every
/// other element of a full vector, starting at an even or odd index.
Instruction *X86::Lifter::liftWidenHalf(FloatType from,
                                        HalfSelection selection) {
  unsigned lanes = operands.vectorLength / 32;
  auto result = b.getVectorType({lanes}, b.getF32Type());
  operands.vectorType = result;
  Value input;
  if (selection != HalfSelection::Broadcast) {
    auto pairType = b.getVectorType({2 * lanes}, from);
    input = selectFromPairs(readOperand(0, pairType),
                            selection == HalfSelection::Odd);
  } else {
    operands.memory.elementType = from;
    Value scalar = b.load(getStorage(&operands.memory));
    input = b.create<vector::Broadcast>(b.getVectorType({lanes}, from), scalar);
  }
  if (!isBFloat(from))
    return writeOperand(0, b.extf(result, input));

  // BF16 expansion copies the bits, preserving even signaling NaNs.
  auto words = b.getVectorType({lanes}, b.getI16Type());
  auto dwords = b.getVectorType({lanes}, b.getI32Type());
  Value wide = b.zext(dwords, b.bitcast(words, input));
  Value shifted = b.shl(wide, b.constant(dwords, 16));
  return writeOperand(0, b.bitcast(result, shifted));
}

/// A complex pair is one dword for memory accesses and writemasking.
/// Only split the real and imaginary halves for the two arithmetic steps.
Instruction *X86::Lifter::liftComplexMultiply(bool accumulate, bool conjugate) {
  unsigned pairs = operands.scalar ? 1 : operands.vectorLength / 32;
  auto packed = b.getVectorType({pairs}, b.getI32Type());
  auto halves = b.getVectorType({2 * pairs}, b.getF16Type());
  operands.vectorType = packed;
  auto &mem = operands.memory;
  if (mem.elementType) {
    mem.elementType = packed;
    if (operands.broadcast)
      mem.elementType = mem.masked ? Type(b.getVectorType({1}, b.getI32Type()))
                                   : Type(b.getI32Type());
  }
  unsigned first = accumulate ? 1 : 0;
  if (operands.scalar)
    operands.upperSource =
        getStorage(std::get<Operands::Storage>(operands.inputs[first]));
  Value acc = accumulate ? readOperand(0) : Value();
  Value lhs = b.bitcast(halves, readOperand(first));
  Value rhs = b.bitcast(halves, readOperand(first + 1));
  SmallVector<int64_t, 32> real, imag, swap;
  for (unsigned i = 0; i < 2 * pairs; ++i) {
    real.push_back(i & ~1u);
    imag.push_back(i | 1);
    swap.push_back(i ^ 1);
  }
  Value zero = b.constant(halves, 0);
  Value re = b.create<vector::Shuffle>(rhs, zero, real);
  Value im = b.create<vector::Shuffle>(rhs, zero, imag);
  Value swapped = b.create<vector::Shuffle>(lhs, zero, swap);

  // Round the real-source product first. The second FMA subtracts
  // ai * bi in the real lane, or ar * bi in the conjugate imaginary lane.
  Value mode = getRoundingMode();
  Value partial;
  if (accumulate)
    partial = b.fma(lhs, re, b.bitcast(halves, acc), mode);
  else
    partial = b.mul(lhs, re, mode);
  Value signs = b.constant(packed, conjugate ? 0x80000000u : 0x8000u);
  Value signedIm = b.bitcast(halves, b.bitXor(b.bitcast(packed, im), signs));
  Value result = b.fma(swapped, signedIm, partial, mode);
  if (operands.suppressExceptions) {
    partial.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  }
  return writeOperand(0, b.bitcast(packed, result), acc);
}

/// VDPBF16PS and VDPPHPS use the high pair first. Each FMA rounds separately
/// to f32, so reversing the two accumulations can change the result.
Instruction *X86::Lifter::liftHalfDotProduct(FloatType element) {
  unsigned lanes = operands.vectorLength / 32;
  auto packed = b.getVectorType({lanes}, b.getI32Type());
  auto floats = b.getVectorType({lanes}, b.getF32Type());
  Value acc = readOperand(0, floats);
  // The memory and broadcast unit is one packed pair per accumulator.
  operands.vectorType = packed;
  operands.setVectorMemoryType(b);
  Value lhs = readOperand(1), rhs = readOperand(2);
  auto widen = [&](Value value, bool high) -> Value {
    if (isBFloat(element)) {
      if (high)
        return b.bitcast(floats,
                         b.bitAnd(value, b.constant(packed, 0xffff0000)));
      return b.bitcast(floats, b.shl(value, b.constant(packed, 16)));
    }
    // FP16 subnormals widen exactly before the FP32 denormal mode applies.
    auto pairs = b.getVectorType({lanes * 2}, element);
    Value half = selectFromPairs(b.bitcast(pairs, value), high);
    Value wide = b.extf(floats, half);
    wide.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    return wide;
  };
  Value partial = b.fma(widen(lhs, true), widen(rhs, true), acc);
  setFlushToZeroEnvironment(partial);
  Value result = b.fma(widen(lhs, false), widen(rhs, false), partial);
  setFlushToZeroEnvironment(result);
  operands.vectorType = floats;
  return writeOperand(0, result, acc);
}

/// Two-source conversions concatenate the second source below the first.
/// Apply the writemask to individual results after conversion.
Value X86::Lifter::readNarrowingInput(FloatType element, Type to, bool pair) {
  unsigned lanes = operands.vectorLength / element.getWidth();
  operands.vectorType = b.getVectorType({lanes}, element);
  auto &mem = operands.memory;
  if (mem.elementType &&
      isa<Operands::MemoryOperand *>(operands.outputs.front())) {
    mem.elementType = b.getVectorType({lanes}, to);
  } else if (mem.elementType) {
    mem.elementType = operands.vectorType;
    if (operands.broadcast)
      mem.elementType =
          mem.masked ? Type(b.getVectorType({1}, element)) : Type(element);
  }
  // The last operand always holds data. A preceding operand can supply
  // either the high half of a pair or the rounding bias for each lane.
  Value input = readOperand(operands.inputs.size() - 1);
  if (pair) {
    lanes *= 2;
    auto indices = llvm::to_vector_of<int64_t>(llvm::seq(lanes));
    input = b.create<vector::Shuffle>(input, readOperand(0), indices);
  }
  operands.vectorType = b.getVectorType({lanes}, to);
  return input;
}

Instruction *X86::Lifter::liftNarrowHalf(FloatType to, bool pair) {
  Value input = readNarrowingInput(b.getF32Type(), to, pair);
  return writeFloatResult(
      b.truncf(operands.vectorType, input, getRoundingMode()));
}

Instruction *X86::Lifter::liftInt4(bool isSigned) {
  Value input = readNarrowingInput(operands.conversionSource, b.getI4Type(),
                                   operands.inputs.size() == 2);
  // The result is a packed vector of nibbles. NaNs convert to zero and
  // rounding precedes saturation to [-8, 7] or [0, 15].
  Value nearest = b.constant(b.getI2Type(), 0);
  Value result;
  if (isSigned)
    result = b.fptosiSat(operands.vectorType, input, nearest);
  else
    result = b.fptouiSat(operands.vectorType, input, nearest);
  result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  return writeOperand(0, result);
}

Instruction *X86::Lifter::liftBiasedFP4() {
  FloatType from = operands.conversionSource;
  Value input =
      readNarrowingInput(from, operands.conversionResult, /*pair=*/false);
  if (isBFloat(from)) {
    // Both encodings use the exponent and fraction of a rounded FP16
    // value. Widening through FP32 preserves all bits of the BF16 input.
    unsigned lanes = operands.vectorLength / 16;
    Value wide = b.extf(b.getVectorType({lanes}, b.getF32Type()), input);
    input = b.truncf(b.getVectorType({lanes}, b.getF16Type()), wide);
    input.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  }
  auto words = cast<VectorType>(getIntSameWidth(input.getType()));
  Value bias = readOperand(0, words);
  Value raw = b.bitcast(words, input);
  Value sign =
      b.bitAnd(b.lshr(raw, b.constant(words, 12)), b.constant(words, 8));
  Value exponent =
      b.bitAnd(b.lshr(raw, b.constant(words, 10)), b.constant(words, 31));
  // Bit seven of the biased high three fraction bits becomes the single
  // E2M1 fraction bit. Higher bits of each bias word cannot affect it.
  Value high =
      b.bitAnd(b.lshr(raw, b.constant(words, 7)), b.constant(words, 7));
  Value fraction = b.bitAnd(b.lshr(b.add(high, bias), b.constant(words, 7)),
                            b.constant(words, 1));
  Value rebased =
      b.shl(b.sub(exponent, b.constant(words, 14)), b.constant(words, 1));
  Value magnitude = b.maxsi(b.bitOr(rebased, fraction), b.constant(words, 0));
  magnitude = b.minui(magnitude, b.constant(words, 7));
  Value encoded = b.select(b.isFPClass(input, llvm::fcNan),
                           b.constant(words, 8), b.bitOr(sign, magnitude));
  Value nibbles = b.trunc(getIntSameWidth(operands.vectorType), encoded);
  return writeOperand(0, b.bitcast(operands.vectorType, nibbles));
}

/// Biased rounding adds bits from the first source to the significand of
/// the second. Carry can change both the exponent and the subnormal shift.
Instruction *X86::Lifter::liftBiasedFP8(bool saturate) {
  FloatType from = operands.conversionSource, to = operands.conversionResult;
  Value input = readNarrowingInput(from, to, /*pair=*/false);
  auto words = cast<VectorType>(getIntSameWidth(input.getType()));
  Type bytes = getIntSameWidth(operands.vectorType);
  auto c = [&](int64_t n) -> Value { return b.constant(words, n); };
  bool half = from == b.getF16Type();
  bool bf16 = isBFloat(from);
  bool e5 = to == b.getF8E5M2Type();
  unsigned srcBits = APFloat::semanticsPrecision(from.getFloatSemantics()) - 1;
  unsigned dstBits = e5 ? 2 : 3;
  unsigned discarded = srcBits - dstBits;
  int hidden = 1 << srcBits;
  Value raw = b.bitcast(words, input);
  Value sign = b.bitAnd(b.lshr(raw, c(from.getWidth() - 8)), c(0x80));
  Value fraction = b.bitAnd(raw, c(hidden - 1));
  Value exp = b.bitAnd(b.lshr(raw, c(srcBits)), c(half ? 31 : 255));
  if (half && e5) {
    // FP16 subnormals can reach E5M2. Normalize before adding the bias
    // so that it applies relative to the leading one, even below 2^-14.
    Value shift = b.sub(b.ctlz(fraction), c(5));
    Value subnormal = b.eq(exp, c(0));
    exp = b.select(subnormal, b.sub(c(1), shift), exp);
    Value normalized = b.bitAnd(b.shl(fraction, shift), c(hidden - 1));
    fraction = b.select(subnormal, normalized, fraction);
  }
  if (int delta = (half ? 15 : 127) - (e5 ? 15 : 7))
    exp = b.sub(exp, c(delta));
  Value bias = readOperand(0, words);
  if (bf16) {
    bias = b.sext(words, b.trunc(bytes, bias));
  } else if (half) {
    bias = b.bitAnd(bias, c(255));
    if (!e5)
      bias = b.lshr(bias, c(1));
  } else {
    bias = b.bitAnd(bias, c((1 << discarded) - 1));
  }

  Value sum = b.add(fraction, bias);
  Value carry = b.ult(c(hidden - 1), sum);
  Value biasedExp = b.add(exp, b.zext(words, carry));
  // BF16 uses a signed byte and resets the fraction on exponent carry.
  Value biased = bf16 ? Value(b.select(carry, c(0), sum))
                      : Value(b.bitAnd(sum, c(hidden - 1)));
  Value normal =
      b.bitOr(b.shl(biasedExp, c(dstBits)), b.lshr(biased, c(discarded)));
  Value limit = c(e5 ? (saturate ? 0x7b : 0x7c) : (saturate ? 0x7e : 0x7f));
  Value magnitude = b.minui(normal, limit);
  Value small = c(0);
  if (half || (!bf16 && e5)) {
    // Truncate the implicit leading bit along with the fraction. Cap the
    // count one bit beyond the significand for inputs that round to zero.
    Value shift = b.minui(b.sub(c(discarded + 1), biasedExp), c(srcBits + 1));
    small = b.lshr(b.bitOr(biased, c(hidden)), shift);
  }
  Value underflow = b.slt(bf16 ? exp : biasedExp, c(1));
  magnitude = b.select(underflow, small, magnitude);
  // E5M2 quiets NaNs and retains one payload bit for FP16 and FP32.
  Value nan = c(e5 ? 0x7e : 0x7f);
  if (e5 && !bf16)
    nan = b.bitOr(nan, b.bitAnd(b.lshr(raw, c(discarded)), c(1)));
  magnitude = b.select(b.isFPClass(input, llvm::fcNan), nan, magnitude);
  Value result = b.trunc(bytes, b.bitOr(sign, magnitude));
  return writeOperand(0, b.bitcast(operands.vectorType, result));
}

Instruction *X86::Lifter::liftNarrowFloat(bool saturate, bool roundToOdd) {
  FloatType from = operands.conversionSource, to = operands.conversionResult;
  Value input = readNarrowingInput(from, to, operands.inputs.size() == 2);
  Type type = input.getType();
  // An unsigned block scale discards the sign, including for infinities.
  bool scale = to == b.getF8E5M3FNUType();
  if (scale) {
    Type bits = getIntSameWidth(type);
    Value mask = b.constant(
        bits, APInt::getSignedMaxValue(from.getWidth()).getSExtValue());
    input = b.bitcast(type, b.bitAnd(b.bitcast(bits, input), mask));
  }
  // Clamp in the wider format, where the endpoint is exactly representable.
  // IEEE minimum and maximum propagate NaNs through the clamp.
  if (saturate) {
    double limit =
        APFloat::getLargest(to.getFloatSemantics()).convertToDouble();
    if (from.getWidth() == 8) {
      // FP8 to finite-only FP4 or FP6 saturates even NaNs to the
      // endpoint of the same sign. The magnitude encoding is monotonic.
      Type bits = getIntSameWidth(type);
      Value raw = b.bitcast(bits, input);
      Value sign = b.bitAnd(raw, b.constant(bits, 0x80));
      Value magnitude = b.bitAnd(raw, b.constant(bits, 0x7f));
      Value max = b.bitcast(bits, b.constant(type, limit));
      input = b.bitcast(type, b.bitOr(sign, b.minui(magnitude, max)));
    } else {
      // For half and bfloat inputs the FP4 NaN sentinel is negative zero.
      if (to == b.getF4E2M1FNType())
        input = b.select(b.isFPClass(input, llvm::fcNan),
                         b.constant(type, -0.0), input);
      if (!scale)
        input = b.maximumf(input, b.constant(type, -limit));
      input = b.minimumf(input, b.constant(type, limit));
    }
  }
  // Both rounding modes are independent of MXCSR. Round-to-odd truncates
  // toward zero, then sets the low bit if any nonzero bits were lost.
  Value mode;
  if (roundToOdd)
    mode = b.constant(b.getI2Type(), 3);
  Value result = b.truncf(operands.vectorType, input, mode);
  result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  if (roundToOdd) {
    // An exact widening detects discarded bits even for subnormal results.
    // FP32 subnormal inputs always convert to signed zero.
    Value exact = b.eq(input, b.extf(type, result));
    Value sticky = b.select(exact, b.constant(getMaskType(type), 0),
                            b.isFPClass(input, llvm::fcNormal));
    Type bits = getIntSameWidth(operands.vectorType);
    result = b.bitcast(operands.vectorType,
                       b.bitOr(b.bitcast(bits, result), b.zext(bits, sticky)));
  }
  return writeOperand(0, result);
}

Instruction *X86::Lifter::liftPackedConversion(Type from, Type to,
                                               Conversion kind,
                                               unsigned lanes) {
  // The wider side determines the number of active lanes. The physical
  // register on the other side can have unused high bits.
  auto width = [](Type type) {
    if (auto integer = dyn_cast<IntegerType>(type))
      return integer.getWidth();
    return cast<FloatType>(type).getWidth();
  };
  if (!lanes)
    lanes = std::max(operands.vectorLength, 128u) /
            std::max(width(from), width(to));
  VectorType inputType = b.getVectorType({lanes}, from);
  VectorType resultType = b.getVectorType({lanes}, to);
  operands.vectorType = inputType;
  if (operands.memory.elementType) {
    if (isa<Operands::MemoryOperand *>(operands.outputs.front()))
      operands.memory.elementType = resultType;
    else if (!operands.broadcast)
      operands.memory.elementType = inputType;
    else if (operands.memory.masked)
      operands.memory.elementType = b.getVectorType({1}, from);
    else
      operands.memory.elementType = from;
  }

  unsigned index = 0;
  if (inst.getIClass() == XED_ICLASS_CVTPI2PS) {
    // The legacy MMX form replaces only the low two XMM lanes.
    operands.upperSource = getStorage(operands.outputs.front());
    operands.scalar = true;
    index = operands.inputs.size() - 1;
  }
  Value input = readOperand(index);
  operands.vectorType = resultType;
  Value result = convert(input, resultType, kind);
  if (to == b.getI8Type()) {
    // AVX10.2 stores even a signed byte in the low eight bits of the
    // original word or doubleword. Writemasking applies to that whole lane.
    operands.vectorType =
        b.getVectorType({lanes}, b.getIntegerType(width(from)));
    result = b.zext(operands.vectorType, result);
  }
  return writeOperand(0, result);
}

/// At position (i, j), the two matrices hold lhs[i] and rhs[j].
std::pair<Value, Value> X86::Lifter::broadcastRowsAndColumns(Value lhs,
                                                             Value rhs) {
  auto type = cast<VectorType>(lhs.getType());
  int64_t n = type.getShape().front();
  auto matrix = b.getVectorType({n, n}, type.getElementType());
  auto column = b.getVectorType({n, 1}, type.getElementType());
  return {b.create<vector::Broadcast>(matrix, b.bitcast(column, lhs)),
          b.create<vector::Broadcast>(matrix, rhs)};
}

/// Return one valid bit per byte or word. An implicit string ends before
/// the first zero. When there is no zero, subtracting one from the isolated
/// low bit produces an all-ones mask.
Value X86::Lifter::getStringValidity(Value data, Value length) {
  auto type = operands.vectorType;
  unsigned n = type.getShape().front();
  auto bits = b.getIntegerType(n);
  if (!length) {
    Value zeros = b.bitcast(bits, b.eq(data, b.constant(type, 0)));
    return b.sub(b.bitAnd(zeros, b.sub(0, zeros)), 1);
  }

  // i < abs(length) is equivalent to i < length || length < -i.
  // This saturates at n without overflowing on the most negative length.
  auto wide = b.getVectorType({n}, length.getType());
  Value indices = b.create<vector::Step>(wide);
  Value count = b.create<vector::Broadcast>(wide, length);
  Value positive = b.slt(indices, count);
  Value negative = b.slt(count, b.sub(0, indices));
  return b.bitcast(bits, b.bitOr(positive, negative));
}

/// Compute IntRes1. A bit at position j describes a match starting at
/// element j of the second string. Pack each row of comparisons into an
/// integer so that shifts and reductions act on all candidates at once.
Value X86::Lifter::compareStrings(Value lhs, Value rhs, Value validLhs,
                                  Value validRhs, unsigned control) {
  unsigned n = operands.vectorType.getShape().front();
  Type bits = validLhs.getType();
  unsigned mode = (control >> 2) & 3;
  if (mode == 2) {
    // Equal each. Two invalid elements compare equal.
    Value equal = b.bitcast(bits, b.eq(lhs, rhs));
    Value valid = b.bitAnd(validLhs, validRhs);
    Value invalid = b.bitXor(b.bitOr(validLhs, validRhs), b.constant(bits, -1));
    return b.bitOr(b.bitAnd(valid, equal), invalid);
  }

  auto rows = b.getVectorType({n}, bits);
  auto [left, right] = broadcastRowsAndColumns(lhs, rhs);
  Value enabled = b.sext(rows, b.bitcast(getMaskType(rows), validLhs));
  auto any = [&](Value tests) -> Value {
    return b.create<vector::Reduction>(vector::CombiningKind::OR, tests);
  };
  if (mode == 1) {
    // Ranges. Each pair of valid left elements gives inclusive bounds.
    auto less = [&](Value x, Value y) -> Value {
      if (control & 2)
        return b.slt(x, y);
      return b.ult(x, y);
    };
    auto within = [&](Value outside, bool odd) {
      Value inside = b.bitXor(b.bitcast(rows, outside), b.constant(rows, -1));
      return selectFromPairs(b.bitAnd(enabled, inside), odd);
    };
    Value low = within(less(right, left), /*odd=*/false);
    Value high = within(less(left, right), /*odd=*/true);
    return b.bitAnd(validRhs, any(b.bitAnd(low, high)));
  }

  Value equal = b.bitcast(rows, b.eq(left, right));
  if (mode == 0) // Equal any.
    return b.bitAnd(validRhs, any(b.bitAnd(enabled, equal)));

  // Equal ordered. Row i must match at j + i. Align failures at j,
  // dropping positions beyond the end of the physical fragment. An invalid
  // left element imposes no constraint, including for the empty pattern.
  Value valid = b.create<vector::Broadcast>(rows, validRhs);
  Value failed = b.bitXor(b.bitAnd(equal, valid), b.constant(rows, -1));
  Value aligned = b.lshr(failed, b.create<vector::Step>(rows));
  return b.bitXor(any(b.bitAnd(enabled, aligned)), b.constant(bits, -1));
}

Instruction *X86::Lifter::liftPackedStringCompare() {
  // The immediate precedes the optional implicit length registers.
  unsigned control =
      std::get<IntegerAttr>(operands.inputs[2]).getValue().getZExtValue();
  unsigned n = control & 1 ? 8 : 16;
  auto type = b.getVectorType({n}, b.getIntegerType(128 / n));
  operands.vectorType = type;
  Value lhs = readOperand(0, type), rhs = readOperand(1, type);
  auto length = [&](unsigned index) -> Value {
    if (operands.inputs.size() == 3)
      return {};
    return b.load(
        getStorage(std::get<Operands::Storage>(operands.inputs[3 + index])));
  };
  Value validLhs = getStringValidity(lhs, length(0));
  Value validRhs = getStringValidity(rhs, length(1));
  Value matches = compareStrings(lhs, rhs, validLhs, validRhs, control);
  Type bits = matches.getType();
  Value all = b.constant(bits, -1);
  // Negative polarity complements every bit, or just valid positions
  // in the second string when masked polarity is requested.
  if (control & 16)
    matches = b.bitXor(matches, control & 32 ? validRhs : all);

  Value dest = getStorage(operands.outputs.front());
  Value result;
  if (cast<IntegerType>(dest.getType()).getWidth() == 128) {
    if (control & 64) {
      Value units = b.sext(type, b.bitcast(getMaskType(type), matches));
      result = b.bitcast(dest.getType(), units);
    } else {
      result = b.zext(dest.getType(), matches);
    }
  } else {
    // Both index directions return the fragment capacity on no match.
    Value index;
    if (control & 64) {
      Value last = b.sub(n - 1, b.ctlz(matches));
      index = b.select(b.eq(matches, b.constant(bits, 0)), b.constant(bits, n),
                       last);
    } else {
      index = b.cttz(matches);
    }
    result = b.zext(dest.getType(), index);
  }

  // CF reports any match, OF the first bit. SF and ZF report short
  // fragments independently of the comparison. AF and PF are cleared.
  Value reg = inst.arch->rflags;
  auto flag = [&](Value condition, unsigned position) -> Value {
    return b.select(condition, b.constant(reg.getType(), 1u << position),
                    b.constant(reg.getType(), 0));
  };
  Value cf =
      flag(b.ult(b.constant(bits, 0), matches), x86::CFAttr::getBitPosition());
  Value of =
      flag(b.trunc(b.getI1Type(), matches), x86::OFAttr::getBitPosition());
  Value sf = flag(b.ult(validLhs, all), x86::SFAttr::getBitPosition());
  Value zf = flag(b.ult(validRhs, all), x86::ZFAttr::getBitPosition());
  Value status =
      mergeArithmeticFlags(b.bitOr(b.bitOr(cf, of), b.bitOr(sf, zf)));
  return b.parallelStore({dest, reg}, {result, status});
}

Instruction *X86::Lifter::liftConflict() {
  auto type = operands.vectorType;
  Value input = readOperand(0);
  Value step = b.create<vector::Step>(type);
  auto [lhs, rhs] = broadcastRowsAndColumns(input, input);
  auto [i, j] = broadcastRowsAndColumns(step, step);
  // Only earlier equal elements contribute to a row's conflict mask.
  // Masked-off destination lanes still participate as source elements.
  Value conflicts = b.bitAnd(b.eq(lhs, rhs), b.ult(j, i));
  int64_t n = type.getShape().front();
  auto rows = b.getVectorType({n}, b.getIntegerType(n));
  return writeOperand(0, b.zext(type, b.bitcast(rows, conflicts)));
}

Instruction *X86::Lifter::liftIntersect() {
  auto [lhs, rhs] = broadcastRowsAndColumns(readOperand(0), readOperand(1));
  int64_t n = operands.vectorType.getShape().front();
  auto bits = b.getIntegerType(n);
  auto rows = b.getVectorType({n}, bits);
  // A nonempty row marks the corresponding element of the first source.
  // OR the rows to collect the matching indices of the second source.
  Value matches = b.bitcast(rows, b.eq(lhs, rhs));
  Value first = b.bitcast(bits, b.ult(b.constant(rows, 0), matches));
  Value second =
      b.create<vector::Reduction>(vector::CombiningKind::OR, matches);
  Value even = getStorage(operands.outputs[0]);
  Value odd = getStorage(operands.outputs[1]);
  return b.parallelStore({even, odd}, {b.zext(even.getType(), first),
                                       b.zext(odd.getType(), second)});
}

Value X86::Lifter::selectFromPairs(Value value, bool odd) {
  unsigned lanes = cast<VectorType>(value.getType()).getShape().front();
  SmallVector<int64_t, 32> indices;
  for (unsigned i = odd ? 1 : 0; i < lanes; i += 2)
    indices.push_back(i);
  // All indices address the first input. Avoid duplicating an entire
  // reduction subtree in the unused input at every level.
  return b.create<vector::Shuffle>(value, b.constant(value.getType(), 0),
                                   indices);
}

std::pair<Value, Value> X86::Lifter::splitPairs(Value value) {
  return {selectFromPairs(value, /*odd=*/false),
          selectFromPairs(value, /*odd=*/true)};
}

Instruction *X86::Lifter::liftWideningReduction(unsigned from, unsigned to,
                                                bool isSigned, bool subtract) {
  auto input = b.getVectorType({128 / from}, b.getIntegerType(from));
  auto wide = b.getVectorType(input.getShape(), b.getIntegerType(to));
  Value lanes = readOperand(0, input);
  if (isSigned)
    lanes = b.sext(wide, lanes);
  else
    lanes = b.zext(wide, lanes);
  for (unsigned group = to / from; group > 1; group /= 2) {
    auto [even, odd] = splitPairs(lanes);
    if (subtract)
      lanes = b.sub(even, odd);
    else
      lanes = b.add(even, odd);
  }
  return writeOperand(0, lanes);
}

Instruction *X86::Lifter::liftMultiplyAdd(bool bytes) {
  VectorType type = operands.vectorType;
  unsigned width = bytes ? 8 : 16;
  unsigned lanes = type.getShape().front() * getElementWidth(type) / width;
  auto source = b.getVectorType({lanes}, b.getIntegerType(width));
  auto wide = b.getVectorType({lanes}, b.getIntegerType(2 * width));
  operands.vectorType = b.getVectorType({lanes / 2}, wide.getElementType());
  // Masked memory is read in pairs, one access per output lane.
  if (operands.memory.elementType && !operands.broadcast)
    operands.memory.elementType = operands.vectorType;
  auto read = [&](unsigned index) -> Value {
    Value pairs = readOperand(index);
    return b.bitcast(source, pairs);
  };
  Value lhs;
  if (bytes)
    lhs = b.zext(wide, read(0));
  else
    lhs = b.sext(wide, read(0));
  Value rhs = b.sext(wide, read(1));
  auto [even, odd] = splitPairs(b.mul(lhs, rhs));
  if (bytes)
    return writeSaturated(even, odd, /*isSigned=*/true, /*subtract=*/false);
  return writeOperand(0, b.add(even, odd));
}

Value X86::Lifter::clampSigned(Value value, unsigned width, bool symmetric) {
  auto element = cast<IntegerType>(getLiteralType(value.getType()));
  auto limit = [&](APInt bits) -> Value {
    auto wide = b.getIntegerAttr(element, bits.sext(element.getWidth()));
    return b.create<Constant>(value.getType(), wide);
  };
  // Symmetric narrowing reserves the most negative code point.
  Value min = limit(APInt::getSignedMinValue(width) + symmetric);
  Value max = limit(APInt::getSignedMaxValue(width));
  return b.minsi(max, b.maxsi(value, min));
}

Instruction *X86::Lifter::liftMultiplyAccumulate(unsigned width, MACLanes lanes,
                                                 bool saturate) {
  unsigned resultWidth = lanes == MACLanes::All ? width : width * 2;
  auto input = b.getVectorType({128 / width}, b.getIntegerType(width));
  auto type =
      b.getVectorType({128 / resultWidth}, b.getIntegerType(resultWidth));
  // Wrapping arithmetic can discard high product bits immediately.
  // For saturation retain the full product and a carry bit for a wide
  // accumulator, then clamp once after adding the third source.
  unsigned bits = saturate ? std::max(2 * width, resultWidth + 1) : resultWidth;
  auto read = [&](unsigned index) -> Value {
    Value value = readOperand(index, input);
    if (lanes == MACLanes::Even || lanes == MACLanes::Odd)
      value = selectFromPairs(value, lanes == MACLanes::Odd);
    if (bits == width)
      return value;
    auto shape = cast<VectorType>(value.getType()).getShape();
    return b.sext(b.getVectorType(shape, b.getIntegerType(bits)), value);
  };
  Value product = b.mul(read(0), read(1));
  if (lanes == MACLanes::Pairs) {
    auto [even, odd] = splitPairs(product);
    product = b.add(even, odd);
  }
  Value acc = readOperand(2, type);
  if (!saturate)
    return writeOperand(0, b.add(product, acc));
  Value sum = b.add(product, b.sext(product.getType(), acc));
  return writeOperand(0, b.trunc(type, clampSigned(sum, resultWidth)));
}

Instruction *X86::Lifter::liftDotProduct(unsigned width, bool lhsSigned,
                                         bool rhsSigned, bool saturate) {
  Value acc = readOperand(0);
  Value result = accumulateDotProduct(acc, readOperand(1), readOperand(2),
                                      width, lhsSigned, rhsSigned, saturate);
  return writeOperand(0, result, acc);
}

Instruction *X86::Lifter::liftFourDotProduct(bool saturate) {
  Value acc = readOperand(0);
  Value tuple = loadFourElements();
  Value result = acc;
  // Each pair of signed words updates the dword accumulator. In the
  // saturating form the next pair adds to the already clamped sum.
  for (unsigned i = 0; i < 4; ++i)
    result = accumulateDotProduct(
        result, readOperand(i + 1), splatElement(tuple, i), 16,
        /*lhsSigned=*/true, /*rhsSigned=*/true, saturate);
  return writeOperand(0, result, acc);
}

Value X86::Lifter::accumulateDotProduct(Value acc, Value lhs, Value rhs,
                                        unsigned width, bool lhsSigned,
                                        bool rhsSigned, bool saturate) {
  VectorType type = operands.vectorType;
  unsigned group = 32 / width;
  unsigned count = type.getShape().front() * group;
  auto source = b.getVectorType({count}, b.getIntegerType(width));
  // Saturation occurs once, after accumulating every product in the group.
  IntegerType element = saturate ? b.getI64Type() : b.getI32Type();
  auto productType = b.getVectorType({count}, element);
  auto extend = [&](Value input, bool isSigned) -> Value {
    Value value = b.bitcast(source, input);
    if (isSigned)
      return b.sext(productType, value);
    return b.zext(productType, value);
  };
  Value products = b.mul(extend(lhs, lhsSigned), extend(rhs, rhsSigned));
  for (unsigned size = group; size > 1; size /= 2) {
    auto [even, odd] = splitPairs(products);
    products = b.add(even, odd);
  }
  if (!saturate)
    return b.add(acc, products);

  Type wide = products.getType();
  Value result;
  if (lhsSigned || rhsSigned) {
    result = clampSigned(b.add(b.sext(wide, acc), products), 32);
  } else {
    result = b.add(b.zext(wide, acc), products);
    Value max = b.constant(wide, UINT32_MAX);
    result = b.minui(max, result);
  }
  return b.trunc(type, result);
}

/// The four consecutive source registers share a single 128-bit memory
/// operand. Any live destination lane requires the entire tuple.
Value X86::Lifter::loadFourElements() {
  auto tuple = b.getVectorType({4}, operands.vectorType.getElementType());
  operands.memory.elementType = tuple;
  Value ref = getStorage(&operands.memory);
  if (!operands.mask)
    return b.load(ref);
  Value active = getMask();
  Value any = b.create<vector::Reduction>(vector::CombiningKind::OR, active);
  Value mask = b.create<vector::Broadcast>(getMaskType(tuple), any);
  return b.create<vector::MaskedLoad>(ref, mask, b.constant(tuple, 0));
}

Value X86::Lifter::splatElement(Value tuple, unsigned index) {
  SmallVector<int64_t, 16> indices(operands.vectorType.getShape().front(),
                                   index);
  return b.create<vector::Shuffle>(tuple, b.constant(tuple.getType(), 0),
                                   indices);
}

Instruction *X86::Lifter::liftFourFMA(bool subtract) {
  Value acc = readOperand(0);
  Value tuple = loadFourElements();
  Value mode = getRoundingMode();
  Value result = acc;
  for (unsigned i = 0; i < 4; ++i) {
    Value lhs = readOperand(i + 1);
    if (subtract)
      lhs = negate(lhs);
    result = b.fma(lhs, splatElement(tuple, i), result, mode);
  }
  return writeFloatResult(result, acc);
}

Instruction *X86::Lifter::liftFloatDotProduct(FloatType element) {
  unsigned group = 128 / element.getWidth();
  unsigned lanes = std::max(operands.vectorLength, 128u) / element.getWidth();
  auto type = b.getVectorType({lanes}, element);
  unsigned control = *operands.getControlByte();

  // The high nibble enables products independently in each 128-bit lane.
  // Replace both factors by +0 before multiplication so disabled lanes
  // cannot contribute NaNs or exceptions. The full memory read remains.
  SmallVector<int64_t, 8> indices;
  for (unsigned i = 0; i < lanes; ++i)
    indices.push_back(control & (16u << (i % group)) ? i : lanes);
  Value zero = b.constant(type, 0);
  auto read = [&](unsigned index) -> Value {
    Value value = readOperand(index, type);
    if (llvm::is_contained(indices, lanes))
      return b.create<vector::Shuffle>(value, zero, indices);
    return value;
  };
  Value mode = getRoundingMode();
  Value sum = b.mul(read(0), read(1), mode);
  // The pairwise reduction order is observable in floating-point arithmetic.
  for (unsigned size = group; size > 1; size /= 2) {
    auto [even, odd] = splitPairs(sum);
    sum = b.add(even, odd, mode);
  }
  // The low nibble selects copies of the sum or +0 in the result.
  for (unsigned i = 0; i < lanes; ++i)
    indices[i] = control & (1u << (i % group)) ? i / group : lanes / group;
  return writeOperand(0, b.create<vector::Shuffle>(sum, zero, indices));
}

Instruction *X86::Lifter::liftSumAbsoluteDifferences(SADKind kind) {
  VectorType type = operands.vectorType;
  unsigned bytes = type.getShape().front() * getElementWidth(type) / 8;
  auto input = b.getVectorType({bytes}, b.getI8Type());
  Value lhs = readOperand(0, input), rhs = readOperand(1, input);
  unsigned group = 8;
  if (kind != SADKind::Packed) {
    // Each result word compares a pair of four-byte windows. Build the
    // windows in output order so they share the packed reduction below.
    unsigned control = *operands.getControlByte();
    SmallVector<int64_t, 64> left, right;
    group = 4;
    for (unsigned base = 0; base < bytes; base += 16) {
      for (unsigned i = 0; i < 8; ++i) {
        for (unsigned j = 0; j < group; ++j) {
          if (kind == SADKind::Multiple) {
            // MPSADBW slides the left window across a fixed right dword.
            unsigned offsets = control >> (3 * (base / 16));
            left.push_back(base + (offsets & 4) + i + j);
            right.push_back(base + 4 * (offsets & 3) + j);
          } else {
            // VDBPSADBW permutes right dwords before sliding a window
            // within each eight-byte block. Two results share a left dword.
            unsigned offset = (i / 4) * 8 + i % 4 + j;
            unsigned dword = (control >> (2 * (offset / 4))) & 3;
            left.push_back(base + (i / 2) * 4 + j);
            right.push_back(base + dword * 4 + offset % 4);
          }
        }
      }
    }
    Value zero = b.constant(input, 0);
    lhs = b.create<vector::Shuffle>(lhs, zero, left);
    rhs = b.create<vector::Shuffle>(rhs, zero, right);
  }
  Value diff = b.select(b.ult(lhs, rhs), b.sub(rhs, lhs), b.sub(lhs, rhs));
  auto shape = cast<VectorType>(diff.getType()).getShape();
  Value sum = b.zext(b.getVectorType(shape, b.getI16Type()), diff);
  for (unsigned size = group; size > 1; size /= 2) {
    auto [even, odd] = splitPairs(sum);
    sum = b.add(even, odd);
  }
  if (kind == SADKind::Packed)
    sum = b.zext(b.getVectorType({bytes / 8}, b.getI64Type()), sum);
  return writeOperand(0, sum);
}

Value X86::Lifter::negate(Value value) {
  Type type = value.getType();
  Type bits = getIntSameWidth(type);
  APInt sign = APInt::getSignMask(getFloatWidth(type));
  auto mask = b.getIntegerAttr(getLiteralType(bits), sign);
  return b.bitcast(
      type, b.bitXor(b.bitcast(bits, value), b.create<Constant>(bits, mask)));
}

Value X86::Lifter::negateAlternating(Value value, bool even) {
  unsigned lanes = operands.vectorType.getShape().front();
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < lanes; ++i)
    indices.push_back((i % 2 == 0) == even ? i + lanes : i);
  return b.create<vector::Shuffle>(value, negate(value), indices);
}

Instruction *X86::Lifter::liftHorizontal(bool subtract, bool saturate) {
  Value lhs = readOperand(0), rhs = readOperand(1);
  VectorType type = operands.vectorType;
  unsigned lanes = type.getShape().front();
  unsigned group = std::min(lanes, 128 / getElementWidth(type));
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < lanes; ++i) {
    unsigned lane = i % group;
    unsigned base = i - lane + (lane >= group / 2 ? lanes : 0);
    indices.push_back(base + 2 * (lane % (group / 2)));
  }
  Value even = b.create<vector::Shuffle>(lhs, rhs, indices);
  for (int64_t &i : indices)
    ++i;
  Value odd = b.create<vector::Shuffle>(lhs, rhs, indices);
  if (saturate)
    return writeSaturated(even, odd, /*isSigned=*/true, subtract);
  if (isFloatLike(type)) {
    if (inst.getIClass() == XED_ICLASS_PFPNACC)
      odd = negateAlternating(odd, /*even=*/true);
    if (subtract)
      return writeFloatResult(b.sub(even, odd, getRoundingMode()));
    return writeFloatResult(b.add(even, odd, getRoundingMode()));
  }
  if (subtract)
    return writeOperand(0, b.sub(even, odd));
  return writeOperand(0, b.add(even, odd));
}

Instruction *X86::Lifter::liftFMA(FMAKind kind, unsigned x, unsigned y,
                                  unsigned z) {
  Value inputs[] = {readOperand(0), readOperand(1), readOperand(2)};
  Value lhs = inputs[x], rhs = inputs[y], addend = inputs[z];

  if (kind == FMAKind::NegAdd || kind == FMAKind::NegSub)
    lhs = negate(lhs);
  if (kind == FMAKind::Sub || kind == FMAKind::NegSub)
    addend = negate(addend);
  if (kind == FMAKind::AddSub || kind == FMAKind::SubAdd)
    addend = negateAlternating(addend, kind == FMAKind::AddSub);
  Value result = b.fma(lhs, rhs, addend, getRoundingMode());
  // Only FMA3 forms can carry a writemask. Their first read is the old
  // destination regardless of the multiply/add operand order.
  return writeFloatResult(result, inputs[0]);
}

Instruction *X86::Lifter::liftGroupBroadcast(unsigned width, unsigned count) {
  Value dest = cast<Value>(operands.outputs.front());
  unsigned lanes = cast<IntegerType>(dest.getType()).getWidth() / width;
  auto element = b.getIntegerType(width);
  auto group = b.getVectorType({count}, element);
  operands.vectorType = b.getVectorType({lanes}, element);

  Value source;
  if (operands.memory.elementType) {
    operands.memory.elementType = group;
    Value ref = getStorage(&operands.memory);
    if (operands.memory.masked) {
      // Read a source element if any of its copies is active.
      auto rows = b.getVectorType({lanes / count}, b.getIntegerType(count));
      Value masks = b.bitcast(rows, getMask());
      Value bits =
          b.create<vector::Reduction>(vector::CombiningKind::OR, masks);
      Value active = b.bitcast(getMaskType(group), bits);
      source = b.create<vector::MaskedLoad>(ref, active, b.constant(group, 0));
    } else {
      source = b.load(ref);
    }
  } else {
    source = readOperand(0, group);
  }
  // Broadcast the group along a new leading dimension. This keeps one
  // source access in the printed expression, even for a masked load.
  auto rows = b.getVectorType({lanes / count, count}, element);
  Value repeated = b.create<vector::Broadcast>(rows, source);
  return writeOperand(0, b.bitcast(operands.vectorType, repeated));
}

Instruction *X86::Lifter::liftPermuteHalves() {
  auto type = b.getVectorType({2}, b.getIntegerType(128));
  Value lhs = readOperand(0, type), rhs = readOperand(1, type);
  int64_t imm = *operands.getControlByte();
  int64_t indices[] = {imm & 3, (imm >> 4) & 3};
  Value result = b.create<vector::Shuffle>(lhs, rhs, indices);
  if (imm & 0x88) {
    int64_t clear[] = {imm & 8 ? 2 : 0, imm & 128 ? 2 : 1};
    result = b.create<vector::Shuffle>(result, b.constant(type, 0), clear);
  }
  return writeOperand(0, result);
}

Instruction *X86::Lifter::liftBroadcast(unsigned sourceWidth) {
  if (operands.memory.elementType)
    return writeOperand(0, readOperand(0));

  VectorType type = operands.vectorType;
  auto element = cast<IntegerType>(type.getElementType());
  auto source = sourceWidth ? b.getIntegerType(sourceWidth) : element;
  Value bits =
      b.load(getStorage(std::get<Operands::Storage>(operands.inputs[0])));
  if (bits.getType() != source)
    bits = b.trunc(source, bits);
  if (source != element)
    bits = b.zext(element, bits);
  return writeOperand(0, b.create<vector::Broadcast>(type, bits));
}

Instruction *X86::Lifter::liftMultiplyAdd52(bool high) {
  VectorType type = operands.vectorType;
  auto half = b.getVectorType(type.getShape(), b.getIntegerType(52));
  auto wide = b.getVectorType(type.getShape(), b.getIntegerType(104));
  auto read = [&](unsigned index) {
    return b.zext(wide, b.trunc(half, readOperand(index)));
  };
  Value acc = readOperand(0);
  Value product = b.mul(read(1), read(2));
  if (high)
    product = b.lshr(product, b.constant(wide, 52));
  Value addend = b.zext(type, b.trunc(half, product));
  return writeOperand(0, b.add(acc, addend), acc);
}

Instruction *X86::Lifter::liftHighMultiply(bool isSigned, unsigned roundBits) {
  VectorType type = operands.vectorType;
  auto wide = b.getVectorType(type.getShape(), b.getI32Type());
  auto extend = [&](Value value) -> Value {
    if (isSigned)
      return b.sext(wide, value);
    return b.zext(wide, value);
  };
  Value product = b.mul(extend(readOperand(0)), extend(readOperand(1)));
  // PMULHRSW takes bits 30:15 of the rounded product. PMULHRW takes
  // bits 31:16, so its rounding bias is twice as large.
  if (roundBits)
    product = b.add(product, 1 << (roundBits - 1));
  Value high = b.lshr(product, b.constant(wide, roundBits ? roundBits : 16));
  return writeOperand(0, b.trunc(type, high));
}

Instruction *X86::Lifter::liftEvenMultiply(bool isSigned) {
  VectorType type = operands.vectorType;
  auto narrow = b.getVectorType(type.getShape(), b.getI32Type());
  auto even = [&](Value pairs) -> Value {
    Value value = b.trunc(narrow, pairs);
    if (isSigned)
      return b.sext(type, value);
    return b.zext(type, value);
  };
  return writeOperand(0, b.mul(even(readOperand(0)), even(readOperand(1))));
}

Instruction *X86::Lifter::writeSaturated(Value lhs, Value rhs, bool isSigned,
                                         bool subtract) {
  VectorType type = operands.vectorType;
  Value result;
  if (subtract)
    result = b.sub(lhs, rhs);
  else
    result = b.add(lhs, rhs);
  if (!isSigned) {
    if (subtract)
      return writeOperand(
          0, b.select(b.ult(lhs, rhs), b.constant(type, 0), result));
    return writeOperand(
        0, b.select(b.ult(result, lhs), b.constant(type, -1), result));
  }

  // Saturation is selected by the sign of the left operand on overflow.
  Value zero = b.constant(type, 0);
  Value changesSign = b.bitXor(result, lhs);
  Value overflow =
      b.bitAnd(changesSign, b.bitXor(subtract ? lhs : result, rhs));
  unsigned width = cast<IntegerType>(type.getElementType()).getWidth();
  int64_t signBit = int64_t{1} << (width - 1);
  Value limit = b.select(b.slt(lhs, zero), b.constant(type, -signBit),
                         b.constant(type, signBit - 1));
  return writeOperand(0, b.select(b.slt(overflow, zero), limit, result));
}

Instruction *X86::Lifter::liftPack(unsigned width, bool isSigned) {
  VectorType type = operands.vectorType;
  unsigned size = type.getShape().front() * getElementWidth(type);
  unsigned lanes = size / (2 * width);
  auto source = b.getVectorType({lanes}, b.getIntegerType(2 * width));
  auto narrow = b.getVectorType({lanes}, b.getIntegerType(width));
  operands.vectorType = source;
  if (operands.memory.elementType)
    operands.memory.elementType =
        operands.broadcast ? source.getElementType() : Type(source);

  // PACKUS also interprets the input as signed. Its lower limit is zero.
  int64_t limit = int64_t{1} << (width - isSigned);
  Value min = b.constant(source, isSigned ? -limit : 0);
  Value max = b.constant(source, limit - 1);
  auto pack = [&](Value value) -> Value {
    value = b.select(b.slt(value, min), min, value);
    value = b.select(b.slt(max, value), max, value);
    return b.trunc(narrow, value);
  };
  Value lhs = pack(readOperand(0)), rhs = pack(readOperand(1));
  SmallVector<int64_t, 64> indices;
  unsigned group = std::min(lanes, 128 / (2 * width));
  for (unsigned i = 0; i < lanes; i += group)
    for (unsigned base : {i, i + lanes})
      for (unsigned j = 0; j < group; ++j)
        indices.push_back(base + j);
  operands.vectorType = b.getVectorType({2 * lanes}, narrow.getElementType());
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Instruction *X86::Lifter::liftNarrow(unsigned from, unsigned to,
                                     NarrowKind kind) {
  Value source =
      cast<Value>(std::get<Operands::Storage>(operands.inputs.front()));
  unsigned lanes = cast<IntegerType>(source.getType()).getWidth() / from;
  auto wide = b.getVectorType({lanes}, b.getIntegerType(from));
  auto narrow = b.getVectorType({lanes}, b.getIntegerType(to));
  Value value = readVector(source, wide);
  if (kind == NarrowKind::Unsigned) {
    Value max = b.constant(wide, (int64_t{1} << to) - 1);
    value = b.minui(max, value);
  } else if (kind != NarrowKind::Truncate) {
    value = clampSigned(value, to, kind == NarrowKind::Symmetric);
  }

  operands.vectorType = narrow;
  if (operands.memory.elementType)
    operands.memory.elementType = narrow;
  return writeOperand(0, b.trunc(narrow, value));
}

Instruction *X86::Lifter::liftExtension(bool isSigned, unsigned sourceWidth) {
  VectorType type = operands.vectorType;
  auto sourceType =
      b.getVectorType(type.getShape(), b.getIntegerType(sourceWidth));
  Value input = readOperand(0, sourceType);
  if (isSigned)
    return writeOperand(0, b.sext(type, input));
  return writeOperand(0, b.zext(type, input));
}

/// BF16 and 3DNow comparisons treat subnormals as signed zeros. Apply this to
/// the inputs so subsequent flag queries and min/max selections see
/// the same values, including the sign of a zero returned on a tie.
Value X86::Lifter::prepareCompareOperand(Value value) {
  Type type = value.getType();
  if (!isBFloat(type) && !operands.threeDNow)
    return value;
  unsigned width = getFloatWidth(type);
  Type bits = getIntSameWidth(type);
  Value raw = value;
  if (auto cast = value.getOwner<Bitcast>())
    raw = cast.getInput();
  if (raw.getType() != bits)
    raw = b.bitcast(bits, raw);
  // Both formats have eight exponent bits directly below the sign.
  Value exponent = b.bitAnd(raw, b.constant(bits, 0xffu << (width - 9)));
  Value sign = b.bitAnd(raw, b.constant(bits, 1u << (width - 1)));
  Value zeroExponent = b.eq(exponent, b.constant(bits, 0));
  return b.bitcast(type, b.select(zeroExponent, sign, raw));
}

Instruction *X86::Lifter::liftRange(bool minMax) {
  unsigned control = *operands.getControlByte();
  bool maximum = control & 1;
  bool magnitude = control & 2;
  unsigned signControl = (control >> 2) & 3;
  bool number = minMax && (control & 16);
  Value x = readOperand(0), y = readOperand(1);
  Type type = x.getType();
  Type bits = getIntSameWidth(type);
  unsigned width = getFloatWidth(type);
  Value sign = b.constant(bits, APInt::getSignMask(width).getSExtValue());
  Value absMask =
      b.constant(bits, APInt::getSignedMaxValue(width).getSExtValue());
  auto signBit = [&](Value a) { return b.bitAnd(b.bitcast(bits, a), sign); };
  auto absolute = [&](Value a) {
    return b.bitAnd(b.bitcast(bits, a), absMask);
  };

  // BF16 always flushes subnormals, FP16 always preserves them. For the
  // other formats DAZ affects both the comparison and the returned value.
  Value daz;
  if (width > 16) {
    Value bit = b.trunc(b.getI1Type(), b.lshr(b.load(inst.arch->mxcsr),
                                              b.constant(b.getI32Type(), 6)));
    daz = b.create<vector::Broadcast>(getMaskType(type), bit);
  }
  auto prepare = [&](Value a) -> Value {
    if (!daz)
      return prepareCompareOperand(a);
    Value flush = b.bitAnd(daz, b.isFPClass(a, llvm::fcSubnormal));
    return b.select(flush, b.bitcast(type, signBit(a)), a);
  };
  Value lhs = prepare(x), rhs = prepare(y);
  // The ordinary minimum or maximum also breaks ties between opposite
  // signs of equal magnitude, including the two zeros.
  Value result =
      maximum ? Value(b.maximumf(lhs, rhs)) : Value(b.minimumf(lhs, rhs));
  if (magnitude) {
    Value left = absolute(lhs), right = absolute(rhs);
    Value takeLeft = maximum ? b.ult(right, left) : b.ult(left, right);
    result = b.select(b.eq(left, right), result, b.select(takeLeft, lhs, rhs));
  }
  Value xNaN = b.isFPClass(x, llvm::fcNan);
  Value yNaN = b.isFPClass(y, llvm::fcNan);
  if (number || !minMax)
    result = b.select(yNaN, lhs, b.select(xNaN, rhs, result));

  // Sign selection precedes NaN propagation. VMINMAX ignores a request
  // to copy a NaN's sign when the other source supplies a number.
  if (signControl != 1) {
    Value raw = absolute(result);
    if (signControl == 0) {
      Value source = number ? Value(b.select(xNaN, y, x)) : x;
      raw = b.bitOr(raw, signBit(source));
    } else if (signControl == 3) {
      raw = b.bitOr(raw, sign);
    }
    result = b.bitcast(type, raw);
  }

  // A signaling NaN takes priority over a quiet one, then the first
  // operand wins. VRANGE propagates only signaling NaNs unconditionally.
  Value sx = b.isFPClass(x, llvm::fcSNan);
  Value sy = b.isFPClass(y, llvm::fcSNan);
  Value propagate = b.bitOr(sx, sy);
  Value nan = b.select(sx, x, y);
  if (minMax) {
    nan = b.select(propagate, nan, b.select(xNaN, x, y));
    propagate = number ? b.bitAnd(xNaN, yNaN) : b.bitOr(xNaN, yNaN);
  }
  Value quiet = b.add(nan, 0.0);
  setFloatEnvironment(quiet);
  return writeFloatResult(b.select(propagate, quiet, result));
}

/// Compare just the low elements. The ordered less-than result and both
/// operands remain available when a later instruction requests a condition.
Instruction *X86::Lifter::liftScalarCompare(FloatType type, bool quiet,
                                            bool enhanced) {
  auto readScalar = [&](unsigned index) -> Value {
    auto storage = std::get<Operands::Storage>(operands.inputs[index]);
    if (auto *mem = dyn_cast<Operands::MemoryOperand *>(storage)) {
      mem->elementType = type;
      return b.load(getStorage(mem));
    }
    Value bits = b.load(cast<Value>(storage));
    return b.bitcast(type, b.trunc(b.getIntegerType(type.getWidth()), bits));
  };
  FlagWriteAttrInterface flags;
  if (enhanced)
    flags = b.getAttr<x86::EnhancedCompareFlagsAttr>();
  else
    flags = b.getAttr<x86::CompareFlagsAttr>();
  Lt compare = b.lt(prepareCompareOperand(readScalar(0)),
                    prepareCompareOperand(readScalar(1)), flags);
  // UCOMI signals on signaling NaNs only. SAE suppresses exceptions for
  // either form, without changing the relation reported in EFLAGS.
  if (quiet)
    compare->setAttr("x86.quiet", b.getUnitAttr());
  if (operands.suppressExceptions || isBFloat(type))
    compare->setAttr("x86.sae", b.getUnitAttr());
  return compare;
}

Instruction *X86::Lifter::liftFloatClass() {
  static constexpr llvm::FPClassTest classes[] = {llvm::fcQNan,
                                                  llvm::fcPosZero,
                                                  llvm::fcNegZero,
                                                  llvm::fcPosInf,
                                                  llvm::fcNegInf,
                                                  llvm::fcSubnormal,
                                                  llvm::fcNegNormal |
                                                      llvm::fcNegSubnormal,
                                                  llvm::fcSNan};
  unsigned imm = *operands.getControlByte();
  auto test = llvm::fcNone;
  for (auto [i, bits] : llvm::enumerate(classes))
    if (imm & (1u << i))
      test |= bits;

  return writeMask(testFloatClass(readOperand(0), test));
}

Value X86::Lifter::testFloatClass(Value input, llvm::FPClassTest test) {
  // Under DAZ the subnormal bit patterns belong to the zero class of
  // matching sign. Translate the test so the input remains unmodified.
  auto flushed = test & ~llvm::fcSubnormal;
  if (test & llvm::fcPosZero)
    flushed |= llvm::fcPosSubnormal;
  if (test & llvm::fcNegZero)
    flushed |= llvm::fcNegSubnormal;
  if (isBFloat(input.getType()))
    return b.isFPClass(input, flushed);
  Value result = b.isFPClass(input, test);
  if (flushed == test || operands.x87 ||
      operands.vectorType.getElementType() == b.getF16Type())
    return result;
  Value daz = b.trunc(b.getI1Type(), b.lshr(b.load(inst.arch->mxcsr),
                                            b.constant(b.getI32Type(), 6)));
  Value mask = b.create<vector::Broadcast>(result.getType(), daz);
  return b.select(mask, b.isFPClass(input, flushed), result);
}

/// Build the sixteen possible responses as rows, one column per lane.
/// Only the old destination, input, quieted input and signed infinity
/// vary by lane. Broadcast all other responses from a single constant.
Value X86::Lifter::getFixupResponses(Value previous, Value input) {
  auto type = operands.vectorType;
  auto fp = cast<FloatType>(type.getElementType());
  auto &semantics = fp.getFloatSemantics();
  unsigned width = fp.getWidth();
  int64_t n = type.getShape().front();
  auto bits = getIntSameWidth(type);
  auto row = b.getVectorType({1, n}, b.getIntegerType(width));

  Value src = b.bitcast(bits, input);
  auto pattern = [&](const APFloat &value) {
    return b.constant(bits, value.bitcastToAPInt().getSExtValue());
  };
  Value quiet = b.bitOr(src, pattern(APFloat::getQNaN(semantics)));
  Value sign =
      b.bitAnd(src, b.constant(bits, APInt::getSignMask(width).getSExtValue()));
  Value infinity = b.bitOr(sign, pattern(APFloat::getInf(semantics)));
  auto pair = [&](Value x, Value y) -> Value {
    return b.create<vector::Shuffle>(b.bitcast(row, x), b.bitcast(row, y),
                                     ArrayRef<int64_t>{0, 1});
  };
  Value dynamic =
      b.create<vector::Shuffle>(pair(previous, src), pair(quiet, infinity),
                                ArrayRef<int64_t>{0, 1, 2, 3});

  APInt constants(12 * width, 0);
  unsigned offset = 0;
  auto append = [&](const APFloat &value) {
    constants.insertBits(value.bitcastToAPInt(), offset);
    offset += width;
  };
  append(APFloat::getQNaN(semantics, /*Negative=*/true));
  append(APFloat::getInf(semantics, /*Negative=*/true));
  append(APFloat::getInf(semantics));
  append(APFloat::getZero(semantics, /*Negative=*/true));
  append(APFloat::getZero(semantics));
  for (double value : {-1., 1., 0.5, 90., llvm::numbers::pi_v<double> / 2})
    append(b.getFloatAttr(fp, value).getValue());
  append(APFloat::getLargest(semantics));
  append(APFloat::getLargest(semantics, /*Negative=*/true));
  Value packed = b.constant(
      b.getIntegerAttr(b.getIntegerType(constants.getBitWidth()), constants));
  auto element = row.getElementType();
  Value column = b.bitcast(b.getVectorType({12, 1}, element), packed);
  Value fixed =
      b.create<vector::Broadcast>(b.getVectorType({12, n}, element), column);
  // Move signed infinity to response six, after the three fixed specials.
  static constexpr int64_t order[] = {0, 1, 2,  4,  5,  6,  3,  7,
                                      8, 9, 10, 11, 12, 13, 14, 15};
  Value responses = b.create<vector::Shuffle>(dynamic, fixed, order);
  return b.bitcast(b.getVectorType({16 * n}, fp), responses);
}

Instruction *X86::Lifter::liftFixup() {
  auto type = operands.vectorType;
  auto bits = getIntSameWidth(type);
  unsigned n = type.getShape().front();
  Value old = readOperand(0), source = readOperand(1);
  Value table = b.bitcast(bits, readOperand(2));

  // Classify before performing any floating-point arithmetic. A signaling
  // NaN must select a different nibble from a quiet NaN. DAZ applies only
  // to the source under test, never to the saved destination.
  Value daz = b.trunc(b.getI1Type(), b.lshr(b.load(inst.arch->mxcsr),
                                            b.constant(b.getI32Type(), 6)));
  Value flush = b.bitAnd(b.create<vector::Broadcast>(getMaskType(type), daz),
                         b.isFPClass(source, llvm::fcSubnormal | llvm::fcZero));
  Value input = b.select(flush, b.constant(type, 0.0), source);
  auto choose = [&](Value condition, unsigned index, Value other) -> Value {
    return b.select(condition, b.constant(bits, index), other);
  };
  Value token =
      choose(b.isFPClass(source, llvm::fcNegative), 6, b.constant(bits, 7));
  token = choose(b.isFPClass(source, llvm::fcPosInf), 5, token);
  token = choose(b.isFPClass(source, llvm::fcNegInf), 4, token);
  Value one = b.bitcast(bits, b.constant(type, 1.0));
  token = choose(b.eq(b.bitcast(bits, source), one), 3, token);
  token = choose(b.bitOr(flush, b.isFPClass(source, llvm::fcZero)), 2, token);
  token = choose(b.isFPClass(source, llvm::fcSNan), 1, token);
  token = choose(b.isFPClass(source, llvm::fcQNan), 0, token);

  Value action = b.bitAnd(b.lshr(table, b.mul(token, 4)), b.constant(bits, 15));
  Value indices = action;
  if (n > 1)
    indices =
        b.add(b.mul(action, n), b.create<vector::Step>(cast<VectorType>(bits)));
  Value responses = getFixupResponses(old, input);
  Value result =
      b.create<vector::Shuffle>(responses, b.constant(type, 0.0), indices);
  unsigned report = *operands.getControlByte();
  if (!report || operands.suppressExceptions)
    return writeOperand(0, result, old);

  // The immediate selects sticky invalid (bit 0) and divide-by-zero
  // (bit 2) reports. Disabled lanes contribute neither exception.
  APInt reports(256, 0);
  auto set = [&](unsigned index, unsigned invalid, unsigned divide = 0) {
    unsigned status = (report & invalid ? 1 : 0) | (report & divide ? 4 : 0);
    reports.insertBits(status, 32 * index, 32);
  };
  set(1, 16);
  set(2, 2, 1);
  set(3, 8, 4);
  set(4, 32);
  set(5, 128);
  set(6, 64);
  auto entries = b.getVectorType({8}, b.getI32Type());
  Value packed = b.constant(b.getIntegerAttr(b.getIntegerType(256), reports));
  Value exceptions = b.create<vector::Shuffle>(b.bitcast(entries, packed),
                                               b.constant(entries, 0), token);
  if (operands.mask)
    exceptions =
        b.select(getMask(), exceptions, b.constant(exceptions.getType(), 0));
  Value dest = getStorage(operands.outputs.front()), mxcsr = inst.arch->mxcsr;
  Value status = b.create<vector::Reduction>(vector::CombiningKind::OR,
                                             exceptions, b.load(mxcsr));
  return b.parallelStore({dest, mxcsr},
                         {getVectorWriteback(dest, result, old), status});
}

Instruction *X86::Lifter::liftGetExponent() {
  Value input = readOperand(operands.inputs.size() - 1);
  auto parts = b.frexp(input);
  setFloatEnvironment(parts.getFraction());
  return writeOperand(0, getUnbiasedExponent(input, parts.getExponent()));
}

Value X86::Lifter::getUnbiasedExponent(Value input, Value frexpExponent) {
  Type type = input.getType();
  // frexp normalizes into [0.5, 1), so its exponent is one greater
  // than the unbiased exponent even for a nonzero subnormal input.
  Value exponent = b.sitofp(type, b.sub(frexpExponent, 1));
  constexpr double inf = std::numeric_limits<double>::infinity();
  Value result = b.select(testFloatClass(input, llvm::fcZero),
                          b.constant(type, -inf), exponent);
  result =
      b.select(b.isFPClass(input, llvm::fcInf), b.constant(type, inf), result);
  return propagateNaN(input, result);
}

Value X86::Lifter::propagateNaN(Value input, Value result) {
  // Quiet a signaling NaN without discarding the payload.
  Value quiet = b.add(input, 0.0);
  setFloatEnvironment(quiet);
  return b.select(b.isFPClass(input, llvm::fcNan), quiet, result);
}

Instruction *X86::Lifter::liftGetMantissa() {
  unsigned control = *operands.getControlByte();
  Value input = readOperand(operands.inputs.size() - 2);
  Type type = input.getType();
  Type bits = getIntSameWidth(type);
  auto parts = b.frexp(input);
  Value fraction = parts.getFraction();
  setFloatEnvironment(fraction);

  // frexp supplies a signed fraction of magnitude [0.5, 1). The interval
  // control selects which elements need their exponent raised by one.
  Value one = b.constant(type, 1.0);
  Value result = fraction;
  switch (control & 3) {
  case 0:
    result = b.mul(fraction, 2.0);
    break;
  case 1: {
    // The unbiased exponent is even when the frexp exponent is odd.
    Value odd = b.trunc(getMaskType(type), parts.getExponent());
    result = b.mul(fraction, b.select(odd, b.constant(type, 2.0), one));
    break;
  }
  case 2:
    break;
  case 3: {
    // Fold magnitudes below 0.75 into [1, 1.5).
    auto fp = cast<FloatType>(getLiteralType(type));
    unsigned precision = APFloat::semanticsPrecision(fp.getFloatSemantics());
    Value leading = b.bitAnd(b.bitcast(bits, fraction),
                             b.constant(bits, int64_t(1) << (precision - 2)));
    Value small = b.eq(leading, b.constant(bits, 0));
    result = b.mul(fraction, b.select(small, b.constant(type, 2.0), one));
    break;
  }
  }
  bool clearSign = control & 4;
  bool rejectNegative = control & 8;
  Value negative;
  if (!clearSign || rejectNegative)
    negative = b.slt(b.bitcast(bits, input), b.constant(bits, 0));
  if (clearSign) {
    auto magnitude = APInt::getSignedMaxValue(getFloatWidth(type));
    result =
        b.bitcast(type, b.bitAnd(b.bitcast(bits, result),
                                 b.constant(bits, magnitude.getZExtValue())));
  } else {
    one = b.select(negative, b.constant(type, -1.0), one);
  }
  result = b.select(b.isFPClass(input, llvm::fcInf), one, result);
  if (rejectNegative) {
    Value indefinite =
        b.constant(type, -std::numeric_limits<double>::quiet_NaN());
    result = b.select(negative, indefinite, result);
  }
  // Negative zero maps to a signed unit even when negatives are invalid.
  result = b.select(testFloatClass(input, llvm::fcZero), one, result);
  return writeOperand(0, propagateNaN(input, result));
}

Instruction *X86::Lifter::liftScale() {
  return writeOperand(0, scaleByPowerOfTwo(readOperand(0), readOperand(1)));
}

Value X86::Lifter::scaleByPowerOfTwo(Value input, Value power) {
  Type type = input.getType();
  // Saturation is exact for this purpose: either endpoint already
  // takes every nonzero finite input past the format's exponent range.
  // FSCALE truncates the exponent. The vector forms round it down.
  Value mode;
  if (!operands.x87)
    mode = b.constant(b.getI2Type(), 1);
  Value exponent = b.fptosiSat(getIntSameWidth(type), power, mode);
  if (isBFloat(type))
    setFlushToZeroEnvironment(exponent);
  Value scaled = b.ldexp(input, exponent, getRoundingMode());
  setFloatEnvironment(scaled);

  // A nonfinite exponent contributes 0, +infinity, or a NaN as the
  // scale factor. Multiplication preserves the sign of a finite input
  // and handles 0 * infinity and infinity * 0. Only the vector forms
  // let an infinite exponent override a quiet NaN in the first operand.
  Value base = input;
  if (!operands.x87) {
    Value infinity = b.isFPClass(power, llvm::fcInf);
    Value ignore = b.bitAnd(infinity, b.isFPClass(input, llvm::fcQNan));
    base = b.select(ignore, b.constant(type, 1.0), input);
  }
  Value factor = b.select(b.isFPClass(power, llvm::fcNegInf),
                          b.constant(type, 0.0), power);
  Value special = b.mul(base, factor);
  setFloatEnvironment(special);
  Value finite = b.isFPClass(power, llvm::fcFinite);
  return b.select(finite, scaled, special);
}

Instruction *X86::Lifter::liftFloatCompare(unsigned predicate) {
  Value lhs = prepareCompareOperand(readOperand(0));
  Value rhs = prepareCompareOperand(readOperand(1));
  auto le = [&](Value x, Value y) -> Value {
    return b.bitOr(b.lt(x, y), b.eq(x, y));
  };
  // Predicates 16-31 differ only in signaling behavior. Complement an
  // ordered comparison to include unordered inputs in the result.
  Value result;
  switch (predicate & 15) {
  case 0:
  case 4:
    result = b.eq(lhs, rhs);
    break;
  case 1:
  case 5:
    result = b.lt(lhs, rhs);
    break;
  case 2:
  case 6:
    result = le(lhs, rhs);
    break;
  case 3:
  case 7:
    result = b.bitAnd(b.eq(lhs, lhs), b.eq(rhs, rhs));
    break;
  case 8:
  case 12:
    result = b.bitOr(b.lt(lhs, rhs), b.lt(rhs, lhs));
    break;
  case 9:
  case 13:
    result = le(rhs, lhs);
    break;
  case 10:
  case 14:
    result = b.lt(rhs, lhs);
    break;
  case 11:
  case 15:
    result =
        b.bitAnd(b.eq(lhs, rhs), b.constant(getMaskType(lhs.getType()), 0));
    break;
  }
  switch (predicate & 15) {
  case 3:
  case 4:
  case 5:
  case 6:
  case 8:
  case 9:
  case 10:
  case 15:
    result = b.bitXor(result, b.constant(result.getType(), 1));
  }
  if (operands.maskDestination)
    return writeMask(result);

  // The legacy destination contains bit patterns, not floating-point -1.
  auto type = operands.vectorType;
  auto bits =
      b.getVectorType(type.getShape(), b.getIntegerType(getElementWidth(type)));
  return writeOperand(0, b.bitcast(type, b.sext(bits, result)));
}

Instruction *X86::Lifter::writeComparison(Value predicate) {
  VectorType type = operands.vectorType;
  if (!operands.maskDestination)
    return writeOperand(
        0, b.select(predicate, b.constant(type, -1), b.constant(type, 0)));

  return writeMask(predicate);
}

/// VTESTPS and VTESTPD observe only the sign bit of each lane, including
/// the sign of a NaN or negative zero.
Instruction *X86::Lifter::liftVectorTest(unsigned signWidth) {
  VectorType type = operands.vectorType;
  unsigned width = type.getShape().front() * getElementWidth(type);
  auto lanes =
      b.getVectorType({width / signWidth}, b.getIntegerType(signWidth));
  auto readMask = [&](unsigned index) -> Value {
    Value signs = b.slt(readOperand(index, lanes), b.constant(lanes, 0));
    return b.bitcast(b.getIntegerType(width / signWidth), signs);
  };
  return b.bitAnd(readMask(0), readMask(1), b.getAttr<x86::MaskTestFlagsAttr>())
      .getInstruction();
}

Instruction *X86::Lifter::writeMask(Value predicate) {
  VectorType type = operands.vectorType;
  // Comparisons writing a mask always clear inactive and high bits.
  if (operands.mask)
    predicate = b.bitAnd(predicate, getMask());
  Value dest = getStorage(operands.outputs[0]);
  auto destType = cast<IntegerType>(dest.getType());
  auto bits = b.getIntegerType(type.getShape().front());
  Value packed = b.bitcast(bits, predicate);
  if (bits != destType)
    packed = b.zext(destType, packed);
  return b.store(dest, packed);
}

Instruction *X86::Lifter::liftTernaryLogic() {
  auto type = operands.vectorType;
  auto bits = b.getVectorType({type.getShape().front() * getElementWidth(type)},
                              b.getI1Type());
  Value dest = readOperand(0);
  Value x = b.bitcast(bits, dest);
  Value y = b.bitcast(bits, readOperand(1));
  Value z = b.bitcast(bits, readOperand(2));
  unsigned table = *operands.getControlByte();
  // Each bit position indexes the same truth table with (x, y, z).
  Value zero = b.constant(bits, 0), one = b.constant(bits, 1);
  Value entries[8];
  for (unsigned i = 0; i != 8; ++i)
    entries[i] = (table & (1u << i)) ? one : zero;
  unsigned size = 8;
  for (Value input : {z, y, x}) {
    size /= 2;
    for (unsigned i = 0; i != size; ++i)
      entries[i] = b.select(input, entries[2 * i + 1], entries[2 * i]);
  }
  return writeOperand(0, b.bitcast(type, entries[0]), dest);
}

Instruction *X86::Lifter::liftPackedCompare(bool isSigned, bool xop) {
  Value lhs = readOperand(0), rhs = readOperand(1);
  unsigned predicate = *operands.getControlByte() & 7;
  if (xop) {
    // XOP orders the predicates as LT, LE, GT, GE, EQ, NE, false, true.
    static constexpr uint8_t xopPredicates[] = {1, 2, 6, 5, 0, 4, 3, 7};
    predicate = xopPredicates[predicate];
  }
  auto less = [&](Value x, Value y) -> Value {
    if (isSigned)
      return b.slt(x, y);
    return b.ult(x, y);
  };
  Value result;
  switch (predicate) {
  case 0:
  case 4:
    result = b.eq(lhs, rhs);
    break;
  case 1:
  case 5:
    result = less(lhs, rhs);
    break;
  case 2:
  case 6:
    result = less(rhs, lhs);
    break;
  case 3:
  case 7:
    // Preserve the memory operand even for a constant predicate.
    result =
        b.bitAnd(b.eq(lhs, rhs), b.constant(getMaskType(lhs.getType()), 0));
    break;
  }
  if (predicate == 2 || predicate == 4 || predicate == 5 || predicate == 7)
    result = b.bitXor(result, b.constant(result.getType(), 1));
  return writeComparison(result);
}

Instruction *X86::Lifter::liftByteShift(bool left) {
  Value input = readOperand(0);
  unsigned count = *operands.getControlByte();
  unsigned lanes = operands.vectorType.getShape().front();
  SmallVector<int64_t, 64> indices;
  for (unsigned i = 0; i < lanes; ++i) {
    unsigned lane = i % 16;
    unsigned source = left ? lane - count : lane + count;
    indices.push_back(source < 16 ? i - lane + source : lanes);
  }
  Value zero = b.constant(operands.vectorType, 0);
  return writeOperand(0, b.create<vector::Shuffle>(input, zero, indices));
}

Instruction *X86::Lifter::liftAlign(bool bytes) {
  Value high = readOperand(0), low = readOperand(1);
  unsigned lanes = operands.vectorType.getShape().front();
  unsigned group = bytes ? std::min(lanes, 16u) : lanes;
  unsigned offset = *operands.getControlByte();
  if (!bytes)
    offset %= lanes;
  // PALIGNR shifts past the first half into the high source, then zero.
  // VALIGND/Q wrap the count across the full vector instead.
  if (offset >= group) {
    // Keep the memory read even if the immediate selects only high bytes.
    if (operands.memory.elementType && offset < 2 * group) {
      SmallVector<int64_t, 64> upper;
      for (unsigned i = 0; i < lanes; ++i)
        upper.push_back(lanes + i);
      low = b.create<vector::Shuffle>(low, high, upper);
    } else if (offset < 2 * group) {
      low = high;
    }
    high = b.constant(operands.vectorType, 0);
    offset = std::min(offset - group, group);
  }
  SmallVector<int64_t, 64> indices;
  for (unsigned i = 0; i < lanes; ++i) {
    unsigned source = i % group + offset;
    indices.push_back(i - i % group + source % group +
                      (source >= group ? lanes : 0));
  }
  return writeOperand(0, b.create<vector::Shuffle>(low, high, indices));
}

/// Look up each result element in one vector or two concatenated tables.
/// The first operand of a two-table permute is also the merge destination.
/// Each group of eight control bytes shares one qword of data. A memory
/// broadcast supplies the same qword to all groups.
Value X86::Lifter::readQWordPerByte(unsigned index, VectorType bytes) {
  unsigned count = bytes.getShape().front() / 8;
  auto words = b.getVectorType({count}, b.getI64Type());
  operands.vectorType = words;
  if (llvm::isa<Operands::MemoryOperand *>(
          std::get<Operands::Storage>(operands.inputs[index])))
    operands.setVectorMemoryType(b);
  Value source = readOperand(index);
  operands.vectorType = bytes;
  Value indices = b.lshr(b.create<vector::Step>(bytes), b.constant(bytes, 3));
  return b.create<vector::Shuffle>(source, b.constant(words, 0), indices);
}

Instruction *X86::Lifter::liftPermute(unsigned index) {
  VectorType type = operands.vectorType;
  bool twoTables = operands.inputs.size() == 3;
  Value first = readOperand(0), second = readOperand(1);
  Value indices = index ? second : first;
  Value lhs = index ? first : second;
  Value rhs = twoTables ? readOperand(2) : lhs;
  unsigned size = type.getShape().front() * (twoTables ? 2 : 1);
  indices = b.bitAnd(indices, b.constant(type, size - 1));
  Value result = b.create<vector::Shuffle>(lhs, rhs, indices);
  return writeOperand(0, result, twoTables ? first : Value());
}

Instruction *X86::Lifter::liftLaneShuffle(unsigned groupSize, bool twoTables) {
  VectorType type = operands.vectorType;
  unsigned lanes = type.getShape().front();
  Value source = readOperand(0);
  Value other = twoTables ? readOperand(1) : source;
  Value control = readOperand(twoTables ? 2 : 1);
  Value index = control;
  // VPERMILPD uses bit one of each qword to choose between the pair.
  if (groupSize == 2)
    index = b.lshr(index, b.constant(type, 1));
  groupSize = std::min(groupSize, lanes);
  index = b.bitAnd(index, b.constant(type, groupSize - 1));
  if (lanes > groupSize) {
    Value lane = b.create<vector::Step>(type);
    Value base = b.bitAnd(lane, b.constant(type, -int64_t(groupSize)));
    index = b.bitOr(base, index);
  }
  if (twoTables) {
    // Selector bit 2 chooses the source register independently of the
    // position within the current 128-bit lane.
    Value sourceBit = b.bitAnd(control, b.constant(type, 4));
    Value zero = b.constant(type, 0);
    Value offset =
        b.select(b.eq(sourceBit, zero), zero, b.constant(type, lanes));
    index = b.bitOr(index, offset);
  }
  Value result = b.create<vector::Shuffle>(source, other, index);
  if (twoTables) {
    // M2Z values 2 and 3 keep only selectors with a matching bit 3.
    unsigned match = *operands.getControlByte();
    if (match & 2) {
      Value bit = b.bitAnd(control, b.constant(type, 8));
      Value keep = b.eq(bit, b.constant(type, (match & 1) << 3));
      result = b.select(keep, result, b.constant(type, 0));
    }
  }
  if (getElementWidth(type) == 8) {
    Value zero = b.constant(type, 0);
    result = b.select(b.slt(control, zero), zero, result);
  }
  return writeOperand(0, result);
}

/// Permute groups of two or four elements using an immediate control byte.
/// Word shuffles select only one half of each eight-element group.
Instruction *X86::Lifter::liftShuffle(unsigned groupSize, unsigned start) {
  Value lhs = readOperand(0);
  bool binary = operands.inputs.size() == 3;
  Value rhs = binary ? readOperand(1) : lhs;
  unsigned imm = *operands.getControlByte();
  unsigned lanes = operands.vectorType.getShape().front();
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < lanes; ++i) {
    unsigned lane = i % groupSize;
    if (lane < start || lane >= start + 4) {
      indices.push_back(i);
      continue;
    }
    unsigned offset =
        groupSize == 2 ? (imm >> i) & 1 : (imm >> (2 * (lane - start))) & 3;
    unsigned base = i - lane + start;
    if (binary && lane >= groupSize / 2)
      base += lanes;
    indices.push_back(base + offset);
  }
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

/// BMI and TBM combine a carry-producing arithmetic expression with a
/// logical expression that sets SF and ZF. Keep the writes on their
/// respective producers so rewriting either updates the next condition.
static std::pair<x86::FlagsAttr, x86::FlagsAttr>
splitCarry(x86::FlagsAttr flags) {
  if (!flags)
    return {};
  auto *ctx = flags.getContext();
  auto cf = x86::CFAttr::get(ctx);
  auto rest = llvm::to_vector(flags.getWrittenFlags());
  llvm::erase(rest, cf);
  return {x86::FlagsAttr::get(ctx, {}, {cf}, {}, false),
          x86::FlagsAttr::get(ctx, {}, rest, flags.getUndefinedFlags(), false)};
}

Instruction *X86::Lifter::liftTrailingBits() {
  auto [carry, flags] = splitCarry(inst.getFlags());
  Value x = readOperand(0);
  auto invert = [&](Value value) -> Value {
    return b.bitXor(value, b.constant(value.getType(), -1));
  };
  switch (inst.getIClass()) {
  case XED_ICLASS_BLSI:
    return writeOperand(0, b.bitAnd(x, b.sub(0, x, carry), flags));
  case XED_ICLASS_BLSR:
    return writeOperand(0, b.bitAnd(x, b.sub(x, 1, carry), flags));
  case XED_ICLASS_BLSMSK:
    return writeOperand(0, b.bitXor(x, b.sub(x, 1, carry), flags));
  case XED_ICLASS_BLSFILL:
    return writeOperand(0, b.bitOr(x, b.sub(x, 1, carry), flags));
  case XED_ICLASS_BLSIC:
    return writeOperand(0, b.bitOr(invert(x), b.sub(x, 1, carry), flags));
  case XED_ICLASS_TZMSK:
    return writeOperand(0, b.bitAnd(invert(x), b.sub(x, 1, carry), flags));
  case XED_ICLASS_BLCFILL:
    return writeOperand(0, b.bitAnd(x, b.add(x, 1, carry), flags));
  case XED_ICLASS_BLCI:
    return writeOperand(0, b.bitOr(x, invert(b.add(x, 1, carry)), flags));
  case XED_ICLASS_BLCIC:
    return writeOperand(0, b.bitAnd(invert(x), b.add(x, 1, carry), flags));
  case XED_ICLASS_BLCMSK:
    return writeOperand(0, b.bitXor(x, b.add(x, 1, carry), flags));
  case XED_ICLASS_BLCS:
    return writeOperand(0, b.bitOr(x, b.add(x, 1, carry), flags));
  case XED_ICLASS_T1MSKC:
    return writeOperand(0, b.bitOr(invert(x), b.add(x, 1, carry), flags));
  default:
    llvm_unreachable("expected a trailing bit operation");
  }
}

/// PEXT and PDEP compact and expand vectors of individual bits. The
/// least significant bit is lane zero and unused result bits are zero.
Instruction *X86::Lifter::liftParallelBits(bool deposit) {
  Value input = readOperand(0);
  auto type = cast<IntegerType>(input.getType());
  VectorType bits = b.getVectorType({type.getWidth()}, b.getI1Type());
  Value source = b.bitcast(bits, input);
  Value positions = b.bitcast(bits, readOperand(1));
  Value zero = b.constant(bits, 0);
  Value result;
  if (deposit)
    result = b.create<vector::Expand>(source, positions, zero);
  else
    result = b.create<vector::Compress>(source, positions, zero);
  return writeOperand(0, b.bitcast(type, result));
}

/// SSE4a fields are relative to the low quadword of the destination. XED
/// marks it write-only, but EXTRQ reads the original field and INSERTQ
/// preserves the bits outside the field.
Instruction *X86::Lifter::liftQuadwordField(bool insert) {
  Value dest = getStorage(operands.outputs.front());
  Type type = b.getI64Type();
  Value old = b.trunc(type, b.load(dest));
  Value source;
  if (insert)
    source = readOperand(0);
  Value index, mask, invalid;
  if (auto imm = operands.getControlByte()) {
    unsigned start = *imm & 63;
    unsigned length = std::get<IntegerAttr>(operands.inputs[insert ? 1 : 0])
                          .getValue()
                          .getZExtValue() &
                      63;
    if (!length)
      length = 64;
    if (start + length > 64)
      return b.store(dest, b.unknown(dest.getType()));
    index = b.constant(type, start);
    mask = b.constant(type, llvm::maskTrailingOnes<uint64_t>(length));
  } else {
    // The register form encodes length and index in adjacent bytes.
    // INSERTQ reserves the low half for the data to insert.
    Value control =
        insert ? b.lshr(source, b.constant(dest.getType(), 64)).getResult()
               : readOperand(0);
    control = b.trunc(type, control);
    Value sixBits = b.constant(type, 63);
    index = b.bitAnd(b.lshr(control, b.constant(type, 8)), sixBits);
    Value length = b.bitAnd(control, sixBits);
    Value full = b.constant(type, 64);
    length = b.select(b.eq(length, b.constant(type, 0)), full, length);
    invalid = b.ult(full, b.add(index, length));
    mask = b.sub(b.shl(b.constant(type, 1), length), 1);
  }
  Value low;
  if (insert) {
    Value keep = b.bitXor(b.shl(mask, index), b.constant(type, -1));
    Value field = b.bitAnd(b.trunc(type, source), mask);
    low = b.bitOr(b.bitAnd(old, keep), b.shl(field, index));
  } else {
    low = b.bitAnd(b.lshr(old, index), mask);
  }
  if (invalid)
    low = b.select(invalid, b.unknown(type), low);
  // Both forms leave the upper 64 bits undefined.
  Value high = b.shl(b.unknown(dest.getType()), b.constant(dest.getType(), 64));
  return b.store(dest, b.bitOr(high, b.zext(dest.getType(), low)));
}

/// BEXTR uses the low two bytes of a register or immediate. Shifts past
/// the end yield zero, so a length at least as large as the word produces
/// an all-ones mask and a start beyond the last bit produces zero.
Instruction *X86::Lifter::liftBitExtract() {
  Value input = readOperand(0);
  Type type = input.getType();
  Value start, length;
  if (auto *imm = std::get_if<IntegerAttr>(&operands.inputs[1])) {
    uint64_t control = imm->getValue().getZExtValue();
    start = b.constant(type, control & 255);
    length = b.constant(type, (control >> 8) & 255);
  } else {
    Value control = readOperand(1);
    Value byte = b.constant(type, 255);
    start = b.bitAnd(control, byte);
    length = b.bitAnd(b.lshr(control, b.constant(type, 8)), byte);
  }
  Value mask = b.sub(b.shl(b.constant(type, 1), length), 1);
  Value field = b.bitAnd(b.lshr(input, start), mask, inst.getFlags());
  return writeOperand(0, field);
}

/// A register index into a memory bit string selects both a word and a bit.
/// The word index is signed, so bit -1 selects the preceding word's high bit.
/// An immediate only selects a bit within the addressed word.
Instruction *X86::Lifter::liftBitTest() {
  Value index = readOperand(1);
  auto type = cast<IntegerType>(index.getType());
  unsigned width = type.getWidth();
  Value bit;
  if (auto imm = operands.getControlByte()) {
    bit = b.constant(type, *imm % width);
  } else {
    auto &mem = operands.memory;
    if (mem.elementType) {
      Value word = b.ashr(index, b.constant(type, llvm::Log2_32(width)));
      Value offset = b.mul(word, width / 8);
      Value address =
          mem.getAddress(b, inst.arch->getLinearAddressType(), offset);
      mem.reference = b.deref(mem.elementType, address);
    }
    bit = b.bitAnd(index, b.constant(type, width - 1));
  }

  Value input = readOperand(0);
  Value mask = b.shl(b.constant(type, 1), bit);
  auto flags = b.getAttr<x86::BitTestFlagsAttr>();
  switch (inst.getIClass()) {
  case XED_ICLASS_BT:
    return b.bitAnd(input, mask, flags);
  case XED_ICLASS_BTS:
  case XED_ICLASS_BTS_LOCK:
    return writeOperand(0, b.bitOr(input, mask, flags));
  case XED_ICLASS_BTC:
  case XED_ICLASS_BTC_LOCK:
    return writeOperand(0, b.bitXor(input, mask, flags));
  case XED_ICLASS_BTR:
  case XED_ICLASS_BTR_LOCK:
    // Toggle the selected bit only if it was set.
    return writeOperand(0, b.bitXor(input, b.bitAnd(input, mask, flags)));
  default:
    llvm_unreachable("expected a bit test");
  }
}

/// Scalar shifts mask CL and immediate counts before applying any reduction
/// modulo the operand width. The masked count also controls flag writes.
Value X86::Lifter::readScalarShiftCount(IntegerType type, unsigned index) {
  unsigned mask = type.getWidth() == 64 ? 63 : 31;
  if (auto imm = operands.getControlByte())
    return b.constant(type, *imm & mask);
  Value count = readOperand(index);
  if (count.getType() != type)
    count = b.zext(type, count);
  return b.bitAnd(count, b.constant(type, mask));
}

Value X86::Lifter::getMaskedCount(unsigned index, Type type, unsigned width) {
  if (auto imm = operands.getControlByte())
    return b.constant(type, *imm % width);
  return b.bitAnd(readOperand(index), b.constant(type, width - 1));
}

Instruction *X86::Lifter::liftFunnelShift(bool left, bool rotate) {
  Value input = readOperand(0);
  Value other = rotate ? input : readOperand(1);
  Type type = input.getType();
  unsigned width = operands.vectorType ? getElementWidth(operands.vectorType)
                                       : cast<IntegerType>(type).getWidth();
  Value count = getMaskedCount(rotate ? 1 : 2, type, width);
  if (left)
    return writeOperand(0, b.fshl(input, other, count));
  return writeOperand(0, b.fshr(other, input, count));
}

Instruction *X86::Lifter::liftSignedShift(bool arithmetic) {
  Value input = readOperand(0), count = readOperand(1);
  auto type = operands.vectorType;
  // Only the low byte of each count lane participates. The magnitude
  // is an unsigned shift amount, including 128 when the byte is -128.
  if (type.getElementType() != b.getI8Type()) {
    auto bytes = b.getVectorType(type.getShape(), b.getI8Type());
    count = b.sext(type, b.trunc(bytes, count));
  }
  Value zero = b.constant(type, 0);
  Value magnitude = b.sub(zero, count);
  Value right = arithmetic ? Value(b.ashr(input, magnitude))
                           : Value(b.lshr(input, magnitude));
  return writeOperand(0,
                      b.select(b.slt(count, zero), right, b.shl(input, count)));
}

Value X86::Lifter::readShiftCount() {
  if (auto imm = operands.getControlByte()) {
    if (operands.maskType)
      return b.constant(operands.maskType, *imm);
    return b.constant(operands.vectorType, *imm);
  }

  // A shared count comes from the low 64 bits. Clamp before narrowing
  // so large counts cannot wrap back into the valid range.
  Value count =
      b.load(getStorage(std::get<Operands::Storage>(operands.inputs[1])));
  if (isa<VectorType>(count.getType()))
    count = b.bitcast(b.getIntegerType(128), count);
  if (count.getType() != b.getI64Type())
    count = b.trunc(b.getI64Type(), count);
  VectorType type = operands.vectorType;
  auto element = cast<IntegerType>(type.getElementType());
  if (element.getWidth() < 64) {
    Value limit = b.constant(b.getI64Type(), element.getWidth());
    count = b.trunc(element, b.select(b.ult(count, limit), count, limit));
  }
  return b.create<vector::Broadcast>(type, count);
}

/// VUNPACKB selects one contiguous block of tightly packed fields. A
/// bitcast to iN lanes handles fields crossing byte and lane boundaries.
Instruction *X86::Lifter::liftUnpackBytes() {
  unsigned control = *operands.getControlByte();
  unsigned width = std::max(2u, (control >> 2) & 7);
  // Only complete blocks fit. For 2-bit fields four blocks fit, for
  // 3 and 4 bits two fit, and wider fields always start at bit zero.
  unsigned start = std::min(control & 3, 8 / width - 1);
  VectorType type = operands.vectorType;
  unsigned bits = type.getShape().front() * width;
  auto full = b.getIntegerType(operands.vectorLength);
  Value packed = b.bitcast(full, readOperand(0));
  if (start)
    packed = b.lshr(packed, b.constant(full, start * bits));
  auto fields = b.getVectorType(type.getShape(), b.getIntegerType(width));
  Value values = b.bitcast(fields, b.trunc(b.getIntegerType(bits), packed));
  if (control & 32)
    return writeOperand(0, b.sext(type, values));
  return writeOperand(0, b.zext(type, values));
}

/// PUNPCK selects a half within each 128-bit lane. VPINTERLEAVE selects
/// a half of the entire register, including across 128-bit boundaries.
Instruction *X86::Lifter::liftUnpack(bool high, unsigned groupBits) {
  VectorType type = operands.vectorType;
  unsigned lanes = type.getShape().front();
  unsigned width = cast<IntegerType>(type.getElementType()).getWidth();
  unsigned group = std::min(lanes, groupBits / width);
  Value lhs = readOperand(0);
  // The MMX low forms take only four bytes from memory.
  VectorType sourceType;
  if (!high && operands.memory.elementType && group * width == 64)
    sourceType = b.getVectorType({lanes / 2}, type.getElementType());
  Value rhs = readOperand(1, sourceType);
  SmallVector<int64_t, 16> indices;
  for (unsigned base = 0; base < lanes; base += group) {
    unsigned first = base + (high ? group / 2 : 0);
    for (unsigned j = 0; j < group / 2; ++j) {
      indices.push_back(first + j);
      indices.push_back(lanes + first + j);
    }
  }
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Instruction *X86::Lifter::liftBlockShuffle() {
  Value lhs = readOperand(0), rhs = readOperand(1);
  VectorType type = operands.vectorType;
  unsigned lanes = type.getShape().front();
  unsigned group = 128 / cast<IntegerType>(type.getElementType()).getWidth();
  unsigned groups = lanes / group;
  unsigned imm = *operands.getControlByte();
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < groups; ++i) {
    unsigned base = (imm % groups) * group;
    if (i >= groups / 2)
      base += lanes;
    for (unsigned j = 0; j < group; ++j)
      indices.push_back(base + j);
    imm /= groups;
  }
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Instruction *X86::Lifter::liftBlend() {
  Value lhs = readOperand(0), rhs = readOperand(1);
  unsigned imm = *operands.getControlByte();
  unsigned lanes = operands.vectorType.getShape().front();
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < lanes; ++i)
    indices.push_back((imm & (1u << (i % 8))) ? i + lanes : i);
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Value X86::Lifter::getLowDigitAdjust(Value input,
                                     FlagWriteAttrInterface flags) {
  auto aux = stream.getCondition(b, b.getAttr<x86::AuxiliaryCarryAttr>());
  Value carry = succeeded(aux) ? *aux : Value(b.unknown(b.getI1Type()));
  Value digit = b.bitAnd(input, b.constant(input.getType(), 15));
  return b.bitOr(b.ult(b.constant(input.getType(), 9), digit), carry, flags);
}

/// Replace the six arithmetic flags with their values at RFLAGS bit
/// positions. The remaining bits retain their incoming values.
Value X86::Lifter::mergeArithmeticFlags(Value bits) {
  auto effects = b.getAttr<x86::ArithmeticBitsAttr>();
  int64_t mask = 0;
  for (Attribute flag : effects.getWrittenFlags())
    mask |= 1LL << x86::FlagsAttr::getRFlagsBit(flag);
  Value reg = inst.arch->rflags;
  Value other = b.bitAnd(b.load(reg), b.constant(reg.getType(), ~mask));
  return b.bitOr(other, bits, effects);
}

/// Enqueue and Key Locker requests set ZF on failure and clear the
/// other arithmetic flags.
Value X86::Lifter::getFailureFlags(Value failed) {
  auto type = inst.arch->rflags.getType();
  Value bit = b.constant(type, x86::ZFAttr::getBitPosition());
  return mergeArithmeticFlags(b.shl(b.zext(type, failed), bit));
}

Instruction *X86::Lifter::writeCarry(Value carry) {
  Value reg = inst.arch->rflags;
  Value preserved = b.bitAnd(b.load(reg), b.constant(reg.getType(), -2));
  Value bit = b.zext(reg.getType(), carry);
  return b.store(reg, b.bitOr(preserved, bit, b.getAttr<x86::CarryBitAttr>()));
}

FailureOr<Instruction *> X86::Lifter::liftConditionalCompare(bool test) {
  // Both paths access a memory operand. Share its address expression,
  // but keep each load in the block in which it executes.
  Value memory;
  if (operands.memory.elementType)
    memory = getStorage(&operands.memory);
  auto setDefaults = [&](OpBuilder &, Location) {
    if (memory)
      b.load(memory);
    b.store(inst.arch->rflags,
            mergeArithmeticFlags(b.constant(operands.defaultFlags)));
  };
  // The unconditional true forms lower directly to CMP and TEST.
  if (!operands.sourceCondition)
    return b.create<scf::ExecuteRegion>(setDefaults).getInstruction();

  auto condition = stream.getCondition(b, operands.sourceCondition);
  if (failed(condition))
    return b.emitError("cannot resolve condition for ") << inst.getIFormName();
  auto compare = [&](OpBuilder &, Location) {
    auto writes = inst.getFlags().getWrittenFlags();
    SmallVector<Attribute, 1> undefined;
    if (test)
      undefined.push_back(b.getAttr<x86::AFAttr>());
    auto flags =
        x86::FlagsAttr::get(b.getContext(), {}, writes, undefined, false);
    Value lhs = readOperand(0);
    Value rhs = readOperand(1);
    if (test)
      b.bitAnd(lhs, rhs, flags);
    else
      b.sub(lhs, rhs, flags);
  };
  return b.create<scf::If>(*condition, compare, setDefaults).getInstruction();
}

FailureOr<Instruction *>
X86::Lifter::liftConditionalFaultingMove(FlagConditionAttrInterface predicate) {
  auto condition = stream.getCondition(b, predicate);
  if (failed(condition))
    return b.emitError("cannot resolve condition for ") << inst.getIFormName();

  // CFCMOV suppresses the entire memory access, including the address
  // expression, when the condition is false.
  if (!isa<Value>(operands.outputs.front()))
    return b
        .create<scf::If>(
            *condition,
            [&](OpBuilder &, Location) { writeOperand(0, readOperand(0)); })
        .getInstruction();

  Value dest = cast<Value>(operands.outputs.front());
  auto value = b.create<scf::If>(
      *condition,
      [&](OpBuilder &, Location) {
        b.create<scf::Yield>(readOperand(operands.inputs.size() - 1));
      },
      [&](OpBuilder &, Location) {
        if (operands.inputs.size() == 1)
          b.create<scf::Yield>(b.constant(dest.getType(), 0).getResult());
        else
          b.create<scf::Yield>(readOperand(0));
      });
  return b.store(dest, value.getResult(0)).getInstruction();
}

FailureOr<Instruction *>
X86::Lifter::liftLoop(FlagConditionAttrInterface predicate) {
  Value test;
  if (predicate) {
    auto condition = stream.getCondition(b, predicate);
    if (failed(condition))
      return b.emitError("cannot resolve loop condition");
    test = *condition;
  }
  return b
      .create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
        Value next = b.sub(b.load(operands.counter), 1);
        b.store(operands.counter, next);
        Value active = b.ult(b.constant(next.getType(), 0), next);
        if (test)
          active = b.bitAnd(active, test);
        liftBranch(active);
      })
      .getInstruction();
}

Instruction *X86::Lifter::trapIf(Value condition, uint8_t vector) {
  return b.create<scf::If>(condition, [&](OpBuilder &, Location) {
    b.trap(b.constant(b.getI8Type(), vector));
  });
}

Instruction *X86::Lifter::liftBranch(Value condition) {
  return b.create<scf::If>(
      condition, [&](OpBuilder &, Location) { b.jump(readOperand(0)); });
}

FailureOr<Instruction *>
X86::Lifter::liftConditional(FlagConditionAttrInterface predicate) {
  auto resolved = stream.getCondition(b, predicate);
  if (failed(resolved))
    return b.emitError("cannot resolve condition for ") << inst.getIFormName();
  Value condition = *resolved;
  if (operands.outputs.empty())
    return liftBranch(condition);

  Value dest = getStorage(operands.outputs.front());
  if (operands.inputs.empty())
    return b
        .store(dest, b.zext(getElementTypeOrSelf(dest.getType()), condition))
        .getInstruction();

  // CMOV always reads the source, including a potentially faulting load.
  // With a separate APX destination, the first source replaces the old value.
  Value source = readOperand(operands.inputs.size() - 1);
  Value previous =
      operands.inputs.size() == 1 ? Value(b.load(dest)) : readOperand(0);
  return b.store(dest, b.select(condition, source, previous)).getInstruction();
}

Instruction *X86::Lifter::liftDuplicate(unsigned index) {
  VectorType type = operands.vectorType;
  if (operands.memory.elementType == b.getI64Type()) {
    // The 128-bit MOVDDUP memory form reads a single doubleword pair.
    Value source = b.load(getStorage(&operands.memory));
    return writeOperand(0, b.create<vector::Broadcast>(type, source));
  }
  Value source = readOperand(0);
  SmallVector<int64_t, 16> indices;
  unsigned count = type.getShape().front();
  for (unsigned i = 0; i < count; ++i)
    indices.push_back(i - i % 2 + index);
  return writeOperand(0, b.create<vector::Shuffle>(source, source, indices));
}

Instruction *X86::Lifter::liftExtract(unsigned width, unsigned count) {
  Value source =
      cast<Value>(std::get<Operands::Storage>(operands.inputs.front()));
  unsigned lanes = cast<IntegerType>(source.getType()).getWidth() / width;
  auto element = b.getIntegerType(width);
  auto full = b.getVectorType({lanes}, element);
  Value input = readVector(source, full);
  unsigned start = (*operands.getControlByte() % (lanes / count)) * count;
  SmallVector<int64_t, 8> indices;
  for (unsigned i = 0; i < count; ++i)
    indices.push_back(start + i);
  Value value = b.create<vector::Shuffle>(input, input, indices);
  if (count > 1) {
    operands.vectorType = cast<VectorType>(value.getType());
    if (operands.memory.elementType)
      operands.memory.elementType = operands.vectorType;
    return writeOperand(0, value);
  }
  Value dest = getStorage(operands.outputs.front());
  value = b.bitcast(element, value);
  Type result = getElementTypeOrSelf(dest.getType());
  if (result != element)
    value = b.zext(result, value);
  return b.store(dest, value);
}

Instruction *X86::Lifter::liftInsert(unsigned width, unsigned count) {
  Value dest = cast<Value>(operands.outputs.front());
  unsigned lanes = cast<IntegerType>(dest.getType()).getWidth() / width;
  auto element = b.getIntegerType(width);
  auto full = b.getVectorType({lanes}, element);
  auto part = b.getVectorType({count}, element);
  Value lhs = readOperand(0, full);
  Value rhs = readOperand(1, part);
  unsigned start = (*operands.getControlByte() % (lanes / count)) * count;
  SmallVector<int64_t, 16> indices;
  for (unsigned i = 0; i < lanes; ++i)
    indices.push_back(i >= start && i < start + count ? lanes + i - start : i);
  operands.vectorType = full;
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Instruction *X86::Lifter::liftInsertPS() {
  unsigned imm = *operands.getControlByte();
  auto type = b.getVectorType({4}, b.getI32Type());
  bool memory = bool(operands.memory.elementType);
  Value lhs = readOperand(0, type);
  Value rhs =
      readOperand(1, memory ? b.getVectorType({1}, b.getI32Type()) : type);
  int64_t indices[] = {0, 1, 2, 3};
  indices[(imm >> 4) & 3] = 4 + (memory ? 0 : imm >> 6);
  Value result = b.create<vector::Shuffle>(lhs, rhs, indices);
  if (imm & 15) {
    for (unsigned i = 0; i < 4; ++i)
      indices[i] = imm & (1 << i) ? 4 : i;
    result = b.create<vector::Shuffle>(result, b.constant(type, 0), indices);
  }
  return writeOperand(0, result);
}

Instruction *X86::Lifter::liftHalfMove(bool high) {
  auto pair = b.getVectorType({2}, b.getI64Type());
  auto half = b.getVectorType({1}, b.getI64Type());
  Value lhs = readOperand(0, pair);
  if (!isa<Value>(operands.outputs.front())) {
    int64_t index = high ? 1 : 0;
    Value value = b.create<vector::Shuffle>(lhs, lhs, ArrayRef<int64_t>(index));
    return b.store(getStorage(&operands.memory),
                   b.bitcast(b.getI64Type(), value));
  }
  bool memory = bool(operands.memory.elementType);
  Value rhs = readOperand(1, memory ? half : pair);
  int64_t indices[] = {high ? 0 : (memory ? 2 : 3), high ? 2 : 1};
  return writeOperand(0, b.create<vector::Shuffle>(lhs, rhs, indices));
}

Instruction *X86::Lifter::liftLowMove(unsigned width) {
  Value source =
      getStorage(std::get<Operands::Storage>(operands.inputs.front()));
  Value dest = getStorage(operands.outputs.front());
  Value value = b.load(source);
  auto type = b.getIntegerType(width);
  if (value.getType() != type)
    value = b.trunc(type, value);
  Type result = getElementTypeOrSelf(dest.getType());
  if (type != result)
    value = b.zext(result, value);
  return b.store(dest, value);
}

/// Cache operations identify a line by any one of its bytes. XED's
/// nominal line size does not describe a 512-bit memory transfer.
Value X86::Lifter::getCacheLineAddress() {
  operands.memory.elementType = b.getI8Type();
  return getStorage(&operands.memory);
}

Instruction *X86::Lifter::liftPrefetch(PrefetchKind kind, unsigned locality) {
  bool code = kind == PrefetchKind::Instruction;
  // PREFETCHIT0/1 retain their original NOP behavior for all addressing
  // modes other than RIP-relative addressing in 64-bit mode.
  if (code && !operands.memory.ripRelative)
    return b.nop();
  Value base, indices, active;
  if (operands.memory.indexType) {
    // Unlike a gather or scatter, a sparse hint leaves the mask intact.
    std::tie(base, indices) = getIndexedAddress();
    active = getMask();
  } else {
    base = getCacheLineAddress();
  }
  auto hint = b.create<Prefetch>(
      base, indices, active,
      kind == PrefetchKind::Write ? b.getUnitAttr() : UnitAttr(),
      b.getI32IntegerAttr(locality), code ? UnitAttr() : b.getUnitAttr());
  if (kind == PrefetchKind::ReadShared)
    hint->setAttr("x86.cache", b.getAttr<x86::ReadSharedAttr>());
  return hint;
}

/// VSIB uses signed indices and byte scales even for floating-point data.
std::pair<Value, Value> X86::Lifter::getIndexedAddress() {
  const auto &mem = operands.memory;
  auto shape = mem.indexType.getShape();
  auto offsets = b.getVectorType(shape, mem.offsetType);
  Value indices = readVector(mem.index, mem.indexType);
  unsigned bits = getElementWidth(mem.indexType);
  if (bits < mem.offsetType.getWidth())
    indices = b.sext(offsets, indices);
  else if (bits > mem.offsetType.getWidth())
    indices = b.trunc(offsets, indices);
  if (mem.scale > 1)
    indices = b.mul(indices, mem.scale);
  return getIndexedAddress(indices);
}

/// Each byte offset already includes its index contribution. Apply
/// address-size wrapping before adding the segment base.
std::pair<Value, Value> X86::Lifter::getIndexedAddress(Value indices) {
  auto mem = operands.memory;
  auto linear = inst.arch->getLinearAddressType();
  mem.index = {};
  Value base;
  if (linear == mem.offsetType) {
    base = mem.getAddress(b, linear);
  } else {
    base = mem.segmentBase ? Value(b.load(mem.segmentBase))
                           : Value(b.constant(linear, 0));
    mem.segmentBase = {};
    Value start = mem.getAddress(b, mem.offsetType);
    auto offsets = cast<VectorType>(indices.getType());
    Value addresses =
        b.add(b.create<vector::Broadcast>(offsets, start), indices);
    indices = b.zext(b.getVectorType(offsets.getShape(), linear), addresses);
  }
  return {b.deref(mem.elementType, base), indices};
}

/// On normal completion the entire mask register is clear, including
/// unused lanes.
Instruction *X86::Lifter::liftIndexedMemory(bool gather) {
  Value ref, indices;
  std::tie(ref, indices) = getIndexedAddress();
  auto shape = operands.vectorType.getShape();
  Value maskReg = operands.mask;
  Value active;
  if (maskReg) {
    active = getMask();
  } else {
    // AVX2 encodes the mask in a vector register. Only the sign bit of
    // each element controls the access.
    maskReg = getStorage(operands.outputs.back());
    auto type = b.getVectorType(
        shape, b.getIntegerType(getElementWidth(operands.vectorType)));
    active = b.slt(readVector(maskReg, type), b.constant(type, 0));
  }
  Value cleared = b.constant(maskReg.getType(), 0);
  if (!gather)
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      b.create<vector::Scatter>(ref, indices, active, readOperand(0));
      b.store(maskReg, cleared);
    });

  Value dest = getStorage(operands.outputs.front());
  Value old = readVector(dest, operands.vectorType);
  Value data = b.create<vector::Gather>(ref, indices, active, old);
  auto packed =
      b.getIntegerType(shape.front() * getElementWidth(operands.vectorType));
  data = b.bitcast(packed, data);
  if (packed != dest.getType())
    data = b.zext(dest.getType(), data);
  return b.parallelStore({dest, maskReg}, {data, cleared});
}

/// A compaction mask selects lanes of the unpacked vector. The packed
/// side always uses consecutive lanes, including for a memory operand.
Instruction *X86::Lifter::liftCompact(bool expand) {
  if (!operands.mask)
    return liftMove();
  Value active = getMask();
  Value dest = getStorage(operands.outputs.front());
  if (isa<RefType>(dest.getType()))
    return b.create<vector::CompressStore>(dest, active, readOperand(0));

  Value passThru = getPassThru(dest);
  Value result;
  if (operands.memory.elementType)
    result = b.create<vector::ExpandLoad>(getStorage(&operands.memory), active,
                                          passThru);
  else if (expand)
    result = b.create<vector::Expand>(readOperand(0), active, passThru);
  else
    result = b.create<vector::Compress>(readOperand(0), active, passThru);
  // The compaction operation has already merged the pass-through lanes.
  return b.store(dest, b.bitcast(dest.getType(), result));
}

Instruction *X86::Lifter::liftMaskMove(unsigned maskIndex) {
  Value zero = b.constant(operands.vectorType, 0);
  Value active = b.slt(readOperand(maskIndex), zero);
  Value ref = getStorage(&operands.memory);
  if (!isa<Value>(operands.outputs.front()))
    return b.create<vector::MaskedStore>(ref, active,
                                         readOperand(1 - maskIndex));
  return writeOperand(0, b.create<vector::MaskedLoad>(ref, active, zero));
}

Instruction *X86::Lifter::liftMove(Attribute hint) {
  if (operands.memory.masked && isa<Value>(operands.outputs[0])) {
    Value dest = cast<Value>(operands.outputs[0]);
    Value ref = getStorage(&operands.memory);
    Value value =
        b.create<vector::MaskedLoad>(ref, getMask(), getPassThru(dest));
    if (hint)
      value.getOwner()->setAttr("x86.cache", hint);
    return b.store(dest, b.bitcast(dest.getType(), value));
  }
  Value value = readOperand(0);
  Instruction *root = writeOperand(0, value);
  if (hint) {
    auto *access =
        isa<Value>(operands.outputs.front()) ? value.getOwner() : root;
    access->setAttr("x86.cache", hint);
  }
  return root;
}

FailureOr<Instruction *> X86::Lifter::lift() {
  // An addressing mode in a multi-byte NOP or UD instruction does not
  // evaluate an address or read a memory operand.
  switch (inst.getIClass()) {
  case XED_ICLASS_RET_NEAR:
    return b.ret().getInstruction();
  case XED_ICLASS_NOP:
  case XED_ICLASS_PREFETCH_RESERVED:
  case XED_ICLASS_FNOP:
  case XED_ICLASS_FENI8087_NOP:
  case XED_ICLASS_FDISI8087_NOP:
  case XED_ICLASS_FSETPM287_NOP:
    return b.nop().getInstruction();
  case XED_ICLASS_INT1:
    return b.trap(b.constant(b.getI8Type(), 1)).getInstruction();
  case XED_ICLASS_INT3:
    return b.trap(b.constant(b.getI8Type(), 3)).getInstruction();
  case XED_ICLASS_UD0:
  case XED_ICLASS_UD1:
  case XED_ICLASS_UD2:
  case XED_ICLASS_UDB:
    return b.trap(b.constant(b.getI8Type(), 6)).getInstruction();
  default:
    break;
  }
  if (failed(operands.decode(inst)))
    return failure();
  if (operands.x87)
    return liftX87();
  if (operands.segment)
    return liftSegmentTransfer();

  auto flags = inst.getFlags();
  switch (inst.getIClass()) {
  case XED_ICLASS_BSRINIT:
  case XED_ICLASS_BSRMOVF:
  case XED_ICLASS_BSRMOVH:
  case XED_ICLASS_BSRMOVL:
    return liftBlockScales();
  case XED_ICLASS_LDTILECFG:
  case XED_ICLASS_STTILECFG:
  case XED_ICLASS_TILERELEASE:
    return liftTileConfig();
  case XED_ICLASS_TILEMOVCOL:
    return liftTileInsert(/*column=*/true);
  case XED_ICLASS_TILEMOVROW:
    if (isa<VectorType>(getStorage(operands.outputs.front()).getType()))
      return liftTileInsert(/*column=*/false);
    [[fallthrough]];
  case XED_ICLASS_TCVTROWD2PS:
  case XED_ICLASS_TCVTROWPS2BF16H:
  case XED_ICLASS_TCVTROWPS2BF16L:
  case XED_ICLASS_TCVTROWPS2PHH:
  case XED_ICLASS_TCVTROWPS2PHL:
    return liftTileExtract();
  case XED_ICLASS_TOP4MXBSSPS:
  case XED_ICLASS_TDPBSSD:
  case XED_ICLASS_TOP4BSSD:
    return liftTileIntegerProduct(/*lhsSigned=*/true, /*rhsSigned=*/true);
  case XED_ICLASS_TOP4MXBSUPS:
  case XED_ICLASS_TDPBSUD:
  case XED_ICLASS_TOP4BSUD:
    return liftTileIntegerProduct(/*lhsSigned=*/true, /*rhsSigned=*/false);
  case XED_ICLASS_TOP4MXBUSPS:
  case XED_ICLASS_TDPBUSD:
  case XED_ICLASS_TOP4BUSD:
    return liftTileIntegerProduct(/*lhsSigned=*/false, /*rhsSigned=*/true);
  case XED_ICLASS_TOP4MXBUUPS:
  case XED_ICLASS_TDPBUUD:
  case XED_ICLASS_TOP4BUUD:
    return liftTileIntegerProduct(/*lhsSigned=*/false, /*rhsSigned=*/false);
  case XED_ICLASS_TOP8FMXNSSPS:
    return liftTileIntegerProduct(/*lhsSigned=*/true, /*rhsSigned=*/true, 4);
  case XED_ICLASS_TOP8FMXNSUPS:
    return liftTileIntegerProduct(/*lhsSigned=*/true, /*rhsSigned=*/false, 4);
  case XED_ICLASS_TOP8FMXNUSPS:
    return liftTileIntegerProduct(/*lhsSigned=*/false, /*rhsSigned=*/true, 4);
  case XED_ICLASS_TOP8FMXNUUPS:
    return liftTileIntegerProduct(/*lhsSigned=*/false, /*rhsSigned=*/false, 4);
  case XED_ICLASS_TDPBF16PS:
  case XED_ICLASS_TOP2BF16PS:
    return liftTileHalfProduct(b.getBF16Type());
  case XED_ICLASS_TOP2PHPS:
  case XED_ICLASS_TDPFP16PS:
  case XED_ICLASS_TCMMIMFP16PS:
  case XED_ICLASS_TCMMRLFP16PS:
    return liftTileHalfProduct(b.getF16Type());
  case XED_ICLASS_TOP1PD:
    return liftTileOuterProduct(b.getF64Type());
  case XED_ICLASS_TOP1PS:
    return liftTileOuterProduct(b.getF32Type());
  case XED_ICLASS_TOP4MXBF8PS:
  case XED_ICLASS_TDPBF8PS:
    return liftTileFP8Product(b.getF8E5M2Type(), b.getF8E5M2Type());
  case XED_ICLASS_TOP4MXBHF8PS:
  case XED_ICLASS_TDPBHF8PS:
    return liftTileFP8Product(b.getF8E5M2Type(), b.getF8E4M3FNType());
  case XED_ICLASS_TOP4MXHBF8PS:
  case XED_ICLASS_TDPHBF8PS:
    return liftTileFP8Product(b.getF8E4M3FNType(), b.getF8E5M2Type());
  case XED_ICLASS_TOP4MXHF8PS:
  case XED_ICLASS_TDPHF8PS:
    return liftTileFP8Product(b.getF8E4M3FNType(), b.getF8E4M3FNType());
  case XED_ICLASS_TOP8FMXBF4PS:
    return liftTileFP4Product();
  case XED_ICLASS_TILEZERO:
    return liftTileZero();
  case XED_ICLASS_TILELOADD:
  case XED_ICLASS_TILELOADDT1:
  case XED_ICLASS_TILELOADDRS:
  case XED_ICLASS_TILELOADDRST1:
  case XED_ICLASS_TILESTORED:
    return liftTileTransfer();
  case XED_ICLASS_EMMS:
  case XED_ICLASS_FEMMS:
    return b.store(inst.arch->ftw, b.constant(b.getI16Type(), 0xffff))
        .getInstruction();
  case XED_ICLASS_DAA:
  case XED_ICLASS_DAS: {
    // Both digit tests inspect the original byte. Keep the two
    // adjustments in separate nibbles for lazy CF and AF queries.
    auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
    Value cf = succeeded(carry) ? *carry : Value(b.unknown(b.getI1Type()));
    Value input = b.load(inst.arch->al);
    Value low = getLowDigitAdjust(input);
    Value high = b.bitOr(b.ult(b.constant(b.getI8Type(), 0x99), input), cf);
    Value zero = b.constant(b.getI8Type(), 0);
    Value delta =
        b.bitOr(b.select(low, b.constant(b.getI8Type(), 6), zero),
                b.select(high, b.constant(b.getI8Type(), 0x60), zero));
    auto effects = b.getAttr<x86::DecimalAdjustAttr>();
    Value result = inst.getIClass() == XED_ICLASS_DAA
                       ? Value(b.add(input, delta, effects))
                       : Value(b.sub(input, delta, effects));
    return b.store(inst.arch->al, result).getInstruction();
  }
  case XED_ICLASS_AAA:
  case XED_ICLASS_AAS: {
    // Correct the entire pair before masking AL. A carry or borrow out
    // of AL contributes to AH in addition to the explicit change by one.
    Value pair = b.load(inst.arch->ax);
    Value adjust = getLowDigitAdjust(pair, b.getAttr<x86::ASCIIAdjustAttr>());
    Value corrected = inst.getIClass() == XED_ICLASS_AAA
                          ? Value(b.add(pair, 0x106))
                          : Value(b.sub(pair, 0x106));
    Value result = b.select(adjust, corrected, pair);
    return b
        .store(inst.arch->ax,
               b.bitAnd(result, b.constant(b.getI16Type(), 0xff0f)))
        .getInstruction();
  }
  case XED_ICLASS_AAD: {
    // Both operations set SF, ZF and PF from AL alone.
    Value scaled = b.mul(b.load(inst.arch->ah), readOperand(0));
    Value digit = b.add(b.load(inst.arch->al), scaled, flags);
    return b.store(inst.arch->ax, b.zext(b.getI16Type(), digit))
        .getInstruction();
  }
  case XED_ICLASS_AAM: {
    if (*operands.getControlByte() == 0)
      return b.trap(b.constant(b.getI8Type(), 0)).getInstruction();
    Value input = b.load(inst.arch->al), base = readOperand(0);
    Value high = b.divui(input, base);
    Value low = b.sub(input, b.mul(high, base), flags);
    return b.store(inst.arch->ax, join(high, low)).getInstruction();
  }
  case XED_ICLASS_CMC: {
    Value reg = inst.arch->rflags;
    Value complement = b.bitXor(b.load(reg), b.constant(reg.getType(), 1),
                                b.getAttr<x86::ComplementCarryAttr>());
    return b.store(reg, complement).getInstruction();
  }
  case XED_ICLASS_CLC:
  case XED_ICLASS_STC:
  case XED_ICLASS_CLD:
  case XED_ICLASS_STD:
  case XED_ICLASS_CLAC:
  case XED_ICLASS_STAC: {
    bool set = inst.getIClass() == XED_ICLASS_STC ||
               inst.getIClass() == XED_ICLASS_STD ||
               inst.getIClass() == XED_ICLASS_STAC;
    Value reg = inst.arch->rflags;
    Value old = b.load(reg);
    Attribute flag = flags.getWrittenFlags().front();
    int64_t bit = 1 << x86::FlagsAttr::getRFlagsBit(flag);
    FlagWriteAttrInterface effects = flags;
    if (isa<x86::CFAttr>(flag))
      effects = b.getAttr<x86::CarryBitAttr>();
    if (set)
      return b.store(reg, b.bitOr(old, b.constant(reg.getType(), bit), effects))
          .getInstruction();
    return b.store(reg, b.bitAnd(old, b.constant(reg.getType(), ~bit), effects))
        .getInstruction();
  }
  case XED_ICLASS_LAHF: {
    // Bits 3 and 5 are reserved. Bit 1 is fixed to one.
    Value low = b.trunc(b.getI8Type(), b.load(inst.arch->rflags));
    Value status = b.bitAnd(low, b.constant(b.getI8Type(), 0xd5), flags);
    return b.store(inst.arch->ah, b.bitOr(status, b.constant(b.getI8Type(), 2)))
        .getInstruction();
  }
  case XED_ICLASS_SAHF: {
    Value reg = inst.arch->rflags;
    Value old = b.bitAnd(b.load(reg), b.constant(reg.getType(), ~0xd5));
    Value status =
        b.bitAnd(b.load(inst.arch->ah), b.constant(b.getI8Type(), 0xd5));
    Value word = b.bitOr(old, b.zext(reg.getType(), status),
                         b.getAttr<x86::StatusBitsAttr>());
    return b.store(reg, word).getInstruction();
  }
  case XED_ICLASS_SALC: {
    auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
    if (failed(carry))
      return b.emitError("missing carry flag for SALC");
    return b.store(inst.arch->al, b.sext(b.getI8Type(), *carry))
        .getInstruction();
  }
  case XED_ICLASS_IN:
  case XED_ICLASS_INSB:
  case XED_ICLASS_INSW:
  case XED_ICLASS_INSD:
  case XED_ICLASS_REP_INSB:
  case XED_ICLASS_REP_INSW:
  case XED_ICLASS_REP_INSD:
    return liftPortTransfer(/*input=*/true);
  case XED_ICLASS_OUT:
  case XED_ICLASS_OUTSB:
  case XED_ICLASS_OUTSW:
  case XED_ICLASS_OUTSD:
  case XED_ICLASS_REP_OUTSB:
  case XED_ICLASS_REP_OUTSW:
  case XED_ICLASS_REP_OUTSD:
    return liftPortTransfer(/*input=*/false);
  case XED_ICLASS_MOVSB:
  case XED_ICLASS_MOVSW:
  case XED_ICLASS_MOVSD:
  case XED_ICLASS_MOVSQ:
  case XED_ICLASS_REP_MOVSB:
  case XED_ICLASS_REP_MOVSW:
  case XED_ICLASS_REP_MOVSD:
  case XED_ICLASS_REP_MOVSQ:
  case XED_ICLASS_LODSB:
  case XED_ICLASS_LODSW:
  case XED_ICLASS_LODSD:
  case XED_ICLASS_LODSQ:
  case XED_ICLASS_REP_LODSB:
  case XED_ICLASS_REP_LODSW:
  case XED_ICLASS_REP_LODSD:
  case XED_ICLASS_REP_LODSQ:
  case XED_ICLASS_STOSB:
  case XED_ICLASS_STOSW:
  case XED_ICLASS_STOSD:
  case XED_ICLASS_STOSQ:
  case XED_ICLASS_REP_STOSB:
  case XED_ICLASS_REP_STOSW:
  case XED_ICLASS_REP_STOSD:
  case XED_ICLASS_REP_STOSQ:
    return liftString(StringKind::Transfer);
  case XED_ICLASS_CMPSB:
  case XED_ICLASS_CMPSW:
  case XED_ICLASS_CMPSD:
  case XED_ICLASS_CMPSQ:
  case XED_ICLASS_SCASB:
  case XED_ICLASS_SCASW:
  case XED_ICLASS_SCASD:
  case XED_ICLASS_SCASQ:
    return liftString(StringKind::Compare);
  case XED_ICLASS_REPE_CMPSB:
  case XED_ICLASS_REPE_CMPSW:
  case XED_ICLASS_REPE_CMPSD:
  case XED_ICLASS_REPE_CMPSQ:
  case XED_ICLASS_REPE_SCASB:
  case XED_ICLASS_REPE_SCASW:
  case XED_ICLASS_REPE_SCASD:
  case XED_ICLASS_REPE_SCASQ:
    return liftString(StringKind::RepeatEqual);
  case XED_ICLASS_REPNE_CMPSB:
  case XED_ICLASS_REPNE_CMPSW:
  case XED_ICLASS_REPNE_CMPSD:
  case XED_ICLASS_REPNE_CMPSQ:
  case XED_ICLASS_REPNE_SCASB:
  case XED_ICLASS_REPNE_SCASW:
  case XED_ICLASS_REPNE_SCASD:
  case XED_ICLASS_REPNE_SCASQ:
    return liftString(StringKind::RepeatNotEqual);
  case XED_ICLASS_VZEROALL:
  case XED_ICLASS_VZEROUPPER:
    return b
        .create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
          for (auto [i, output] : llvm::enumerate(operands.outputs)) {
            Type type = getStorage(output).getType();
            if (inst.getIClass() == XED_ICLASS_VZEROUPPER)
              writeOperand(i, b.zext(type, readOperand(i)));
            else
              writeOperand(i, b.constant(type, 0));
          }
        })
        .getInstruction();
  case XED_ICLASS_VCVTBIASBF162BF8:
  case XED_ICLASS_VCVTBIASBF162HF8:
  case XED_ICLASS_VCVTBIASPH2BF8:
  case XED_ICLASS_VCVTBIASPH2HF8:
  case XED_ICLASS_VCVTBIASPS2BF8:
  case XED_ICLASS_VCVTBIASPS2HF8:
    return liftBiasedFP8(/*saturate=*/false);
  case XED_ICLASS_VCVTBIASBF162BF8S:
  case XED_ICLASS_VCVTBIASBF162HF8S:
  case XED_ICLASS_VCVTBIASPH2BF8S:
  case XED_ICLASS_VCVTBIASPH2HF8S:
  case XED_ICLASS_VCVTBIASPS2BF8S:
  case XED_ICLASS_VCVTBIASPS2HF8S:
    return liftBiasedFP8(/*saturate=*/true);
  case XED_ICLASS_VCVTBIASBF162BF4S:
  case XED_ICLASS_VCVTBIASPH2BF4S:
    return liftBiasedFP4();
  case XED_ICLASS_VCVTROPS2HF8:
    return liftNarrowFloat(/*saturate=*/false, /*roundToOdd=*/true);
  case XED_ICLASS_VCVTROPS2HF8S:
    return liftNarrowFloat(/*saturate=*/true, /*roundToOdd=*/true);
  case XED_ICLASS_VCVT2BF162BF8:
  case XED_ICLASS_VCVT2BF162HF8:
  case XED_ICLASS_VCVT2BF162UF8:
  case XED_ICLASS_VCVT2PH2BF8:
  case XED_ICLASS_VCVT2PH2HF8:
  case XED_ICLASS_VCVTBF162BF8:
  case XED_ICLASS_VCVTBF162HF8:
  case XED_ICLASS_VCVTBF162UF8:
  case XED_ICLASS_VCVTPH2BF8:
  case XED_ICLASS_VCVTPH2HF8:
  case XED_ICLASS_VCVTPS2BF8:
  case XED_ICLASS_VCVTPS2HF8:
    return liftNarrowFloat(/*saturate=*/false);
  case XED_ICLASS_VCVT2BF162BF4S:
  case XED_ICLASS_VCVT2PH2BF4S:
  case XED_ICLASS_VCVTBF162BF4S:
  case XED_ICLASS_VCVTBF82BF4S:
  case XED_ICLASS_VCVTBF82BF6S:
  case XED_ICLASS_VCVTHF82BF4S:
  case XED_ICLASS_VCVTHF82HF6S:
  case XED_ICLASS_VCVTPH2BF4S:
  case XED_ICLASS_VCVT2BF162BF8S:
  case XED_ICLASS_VCVT2BF162HF8S:
  case XED_ICLASS_VCVT2BF162UF8S:
  case XED_ICLASS_VCVT2PH2BF8S:
  case XED_ICLASS_VCVT2PH2HF8S:
  case XED_ICLASS_VCVTBF162BF8S:
  case XED_ICLASS_VCVTBF162HF8S:
  case XED_ICLASS_VCVTBF162UF8S:
  case XED_ICLASS_VCVTPH2BF8S:
  case XED_ICLASS_VCVTPH2HF8S:
  case XED_ICLASS_VCVTPS2BF8S:
  case XED_ICLASS_VCVTPS2HF8S:
    return liftNarrowFloat(/*saturate=*/true);
  case XED_ICLASS_VCVT2BF162SNS:
  case XED_ICLASS_VCVT2PH2SNS:
  case XED_ICLASS_VCVTBF162SNS:
  case XED_ICLASS_VCVTPH2SNS:
    return liftInt4(/*isSigned=*/true);
  case XED_ICLASS_VCVT2BF162UNS:
  case XED_ICLASS_VCVT2PH2UNS:
  case XED_ICLASS_VCVTBF162UNS:
  case XED_ICLASS_VCVTPH2UNS:
    return liftInt4(/*isSigned=*/false);
  case XED_ICLASS_VCVTHF82PH:
  case XED_ICLASS_VCVTBF82BF16:
  case XED_ICLASS_VCVTHF82BF16:
  case XED_ICLASS_VCVTBF82PS:
  case XED_ICLASS_VCVTHF82PS:
  case XED_ICLASS_VCVTBF42HF8:
  case XED_ICLASS_VCVTBF62HF8:
  case XED_ICLASS_VCVTHF62HF8:
    return liftPackedConversion(operands.conversionSource,
                                operands.conversionResult);
  case XED_ICLASS_VCVTBF162IBS:
    return liftPackedConversion(b.getBF16Type(), b.getI8Type(),
                                Conversion::SatSigned);
  case XED_ICLASS_VCVTBF162IUBS:
    return liftPackedConversion(b.getBF16Type(), b.getI8Type(),
                                Conversion::SatUnsigned);
  case XED_ICLASS_VCVTPH2IBS:
    return liftPackedConversion(b.getF16Type(), b.getI8Type(),
                                Conversion::SatSigned);
  case XED_ICLASS_VCVTPH2IUBS:
    return liftPackedConversion(b.getF16Type(), b.getI8Type(),
                                Conversion::SatUnsigned);
  case XED_ICLASS_VCVTPS2IBS:
    return liftPackedConversion(b.getF32Type(), b.getI8Type(),
                                Conversion::SatSigned);
  case XED_ICLASS_VCVTPS2IUBS:
    return liftPackedConversion(b.getF32Type(), b.getI8Type(),
                                Conversion::SatUnsigned);
  case XED_ICLASS_VCVTTBF162IBS:
    return liftPackedConversion(b.getBF16Type(), b.getI8Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTBF162IUBS:
    return liftPackedConversion(b.getBF16Type(), b.getI8Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPH2IBS:
    return liftPackedConversion(b.getF16Type(), b.getI8Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPH2IUBS:
    return liftPackedConversion(b.getF16Type(), b.getI8Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPS2IBS:
    return liftPackedConversion(b.getF32Type(), b.getI8Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPS2IUBS:
    return liftPackedConversion(b.getF32Type(), b.getI8Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTSD2SIS:
    return liftScalarToInteger(b.getF64Type(), Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTSD2USIS:
    return liftScalarToInteger(b.getF64Type(), Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTSS2SIS:
    return liftScalarToInteger(b.getF32Type(), Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTSS2USIS:
    return liftScalarToInteger(b.getF32Type(), Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPD2DQS:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPD2QQS:
    return liftPackedConversion(b.getF64Type(), b.getI64Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPD2UDQS:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPD2UQQS:
    return liftPackedConversion(b.getF64Type(), b.getI64Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPS2DQS:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPS2QQS:
    return liftPackedConversion(b.getF32Type(), b.getI64Type(),
                                Conversion::SatTruncSigned);
  case XED_ICLASS_VCVTTPS2UDQS:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VCVTTPS2UQQS:
    return liftPackedConversion(b.getF32Type(), b.getI64Type(),
                                Conversion::SatTruncUnsigned);
  case XED_ICLASS_VFMULCPH:
  case XED_ICLASS_VFMULCSH:
    return liftComplexMultiply(/*accumulate=*/false, /*conjugate=*/false);
  case XED_ICLASS_VFCMULCPH:
  case XED_ICLASS_VFCMULCSH:
    return liftComplexMultiply(/*accumulate=*/false, /*conjugate=*/true);
  case XED_ICLASS_VFMADDCPH:
  case XED_ICLASS_VFMADDCSH:
    return liftComplexMultiply(/*accumulate=*/true, /*conjugate=*/false);
  case XED_ICLASS_VFCMADDCPH:
  case XED_ICLASS_VFCMADDCSH:
    return liftComplexMultiply(/*accumulate=*/true, /*conjugate=*/true);
  case XED_ICLASS_VCVT2PS2PHX:
    return liftNarrowHalf(b.getF16Type(), /*pair=*/true);
  case XED_ICLASS_VCVTNE2PS2BF16:
    return liftNarrowHalf(b.getBF16Type(), /*pair=*/true);
  case XED_ICLASS_VCVTNEPS2BF16:
    return liftNarrowHalf(b.getBF16Type(), /*pair=*/false);
  case XED_ICLASS_VBCSTNEBF162PS:
    return liftWidenHalf(b.getBF16Type(), HalfSelection::Broadcast);
  case XED_ICLASS_VBCSTNESH2PS:
    return liftWidenHalf(b.getF16Type(), HalfSelection::Broadcast);
  case XED_ICLASS_VCVTNEEBF162PS:
    return liftWidenHalf(b.getBF16Type(), HalfSelection::Even);
  case XED_ICLASS_VCVTNEOBF162PS:
    return liftWidenHalf(b.getBF16Type(), HalfSelection::Odd);
  case XED_ICLASS_VCVTNEEPH2PS:
    return liftWidenHalf(b.getF16Type(), HalfSelection::Even);
  case XED_ICLASS_VCVTNEOPH2PS:
    return liftWidenHalf(b.getF16Type(), HalfSelection::Odd);
  case XED_ICLASS_CVTSD2SI:
  case XED_ICLASS_VCVTSD2SI:
    return liftScalarToInteger(b.getF64Type(), Conversion::Signed);
  case XED_ICLASS_CVTSD2SS:
  case XED_ICLASS_VCVTSD2SS:
    return liftScalarConversion(b.getF64Type(), b.getF32Type());
  case XED_ICLASS_CVTSI2SD:
  case XED_ICLASS_VCVTSI2SD:
    return liftIntegerToScalar(b.getF64Type(), Conversion::Signed);
  case XED_ICLASS_CVTSI2SS:
  case XED_ICLASS_VCVTSI2SS:
    return liftIntegerToScalar(b.getF32Type(), Conversion::Signed);
  case XED_ICLASS_CVTSS2SD:
  case XED_ICLASS_VCVTSS2SD:
    return liftScalarConversion(b.getF32Type(), b.getF64Type());
  case XED_ICLASS_CVTSS2SI:
  case XED_ICLASS_VCVTSS2SI:
    return liftScalarToInteger(b.getF32Type(), Conversion::Signed);
  case XED_ICLASS_CVTTSD2SI:
  case XED_ICLASS_VCVTTSD2SI:
    return liftScalarToInteger(b.getF64Type(), Conversion::TruncSigned);
  case XED_ICLASS_CVTTSS2SI:
  case XED_ICLASS_VCVTTSS2SI:
    return liftScalarToInteger(b.getF32Type(), Conversion::TruncSigned);
  case XED_ICLASS_VCVTSD2SH:
    return liftScalarConversion(b.getF64Type(), b.getF16Type());
  case XED_ICLASS_VCVTSD2USI:
    return liftScalarToInteger(b.getF64Type(), Conversion::Unsigned);
  case XED_ICLASS_VCVTSH2SD:
    return liftScalarConversion(b.getF16Type(), b.getF64Type());
  case XED_ICLASS_VCVTSH2SI:
    return liftScalarToInteger(b.getF16Type(), Conversion::Signed);
  case XED_ICLASS_VCVTSH2SS:
    return liftScalarConversion(b.getF16Type(), b.getF32Type());
  case XED_ICLASS_VCVTSH2USI:
    return liftScalarToInteger(b.getF16Type(), Conversion::Unsigned);
  case XED_ICLASS_VCVTSI2SH:
    return liftIntegerToScalar(b.getF16Type(), Conversion::Signed);
  case XED_ICLASS_VCVTSS2SH:
    return liftScalarConversion(b.getF32Type(), b.getF16Type());
  case XED_ICLASS_VCVTSS2USI:
    return liftScalarToInteger(b.getF32Type(), Conversion::Unsigned);
  case XED_ICLASS_VCVTTSD2USI:
    return liftScalarToInteger(b.getF64Type(), Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTSH2SI:
    return liftScalarToInteger(b.getF16Type(), Conversion::TruncSigned);
  case XED_ICLASS_VCVTTSH2USI:
    return liftScalarToInteger(b.getF16Type(), Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTSS2USI:
    return liftScalarToInteger(b.getF32Type(), Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTUSI2SD:
    return liftIntegerToScalar(b.getF64Type(), Conversion::Unsigned);
  case XED_ICLASS_VCVTUSI2SH:
    return liftIntegerToScalar(b.getF16Type(), Conversion::Unsigned);
  case XED_ICLASS_VCVTUSI2SS:
    return liftIntegerToScalar(b.getF32Type(), Conversion::Unsigned);
  case XED_ICLASS_CVTDQ2PD:
  case XED_ICLASS_VCVTDQ2PD:
    return liftPackedConversion(b.getI32Type(), b.getF64Type());
  case XED_ICLASS_PI2FW:
  case XED_ICLASS_PI2FD: {
    // PI2FW uses only the low word of each doubleword. PI2FD always
    // rounds toward zero, even on implementations with nearest arithmetic.
    Value input = readOperand(1, b.getVectorType({2}, b.getI32Type()));
    Value mode;
    if (inst.getIClass() == XED_ICLASS_PI2FW)
      input = b.trunc(b.getVectorType({2}, b.getI16Type()), input);
    else
      mode = b.constant(b.getI2Type(), 3);
    return writeOperand(0, b.sitofp(operands.vectorType, input, mode));
  }
  case XED_ICLASS_PF2IW:
  case XED_ICLASS_PF2ID: {
    auto dwords = b.getVectorType({2}, b.getI32Type());
    bool words = inst.getIClass() == XED_ICLASS_PF2IW;
    auto resultType = words ? b.getVectorType({2}, b.getI16Type()) : dwords;
    Value result = b.fptosiSat(resultType, readOperand(1));
    if (words)
      result = b.sext(dwords, result);
    return writeOperand(0, result);
  }
  case XED_ICLASS_CVTDQ2PS:
  case XED_ICLASS_VCVTDQ2PS:
    return liftPackedConversion(b.getI32Type(), b.getF32Type());
  case XED_ICLASS_CVTPD2DQ:
  case XED_ICLASS_VCVTPD2DQ:
    return liftPackedConversion(b.getF64Type(), b.getI32Type());
  case XED_ICLASS_CVTPD2PI:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::Signed, /*lanes=*/2);
  case XED_ICLASS_CVTPD2PS:
  case XED_ICLASS_VCVTPD2PS:
    return liftPackedConversion(b.getF64Type(), b.getF32Type());
  case XED_ICLASS_CVTPI2PD:
    return liftPackedConversion(b.getI32Type(), b.getF64Type(),
                                Conversion::Signed, /*lanes=*/2);
  case XED_ICLASS_CVTPI2PS:
    return liftPackedConversion(b.getI32Type(), b.getF32Type(),
                                Conversion::Signed, /*lanes=*/2);
  case XED_ICLASS_CVTPS2DQ:
  case XED_ICLASS_VCVTPS2DQ:
    return liftPackedConversion(b.getF32Type(), b.getI32Type());
  case XED_ICLASS_CVTPS2PD:
  case XED_ICLASS_VCVTPS2PD:
    return liftPackedConversion(b.getF32Type(), b.getF64Type());
  case XED_ICLASS_CVTPS2PI:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::Signed, /*lanes=*/2);
  case XED_ICLASS_CVTTPD2DQ:
  case XED_ICLASS_VCVTTPD2DQ:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_CVTTPD2PI:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::TruncSigned, /*lanes=*/2);
  case XED_ICLASS_CVTTPS2DQ:
  case XED_ICLASS_VCVTTPS2DQ:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_CVTTPS2PI:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::TruncSigned, /*lanes=*/2);
  case XED_ICLASS_VCVTDQ2PH:
    return liftPackedConversion(b.getI32Type(), b.getF16Type());
  case XED_ICLASS_VCVTPD2PH:
    return liftPackedConversion(b.getF64Type(), b.getF16Type());
  case XED_ICLASS_VCVTPD2QQ:
    return liftPackedConversion(b.getF64Type(), b.getI64Type());
  case XED_ICLASS_VCVTPD2UDQ:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPD2UQQ:
    return liftPackedConversion(b.getF64Type(), b.getI64Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPH2DQ:
    return liftPackedConversion(b.getF16Type(), b.getI32Type());
  case XED_ICLASS_VCVTPH2PD:
    return liftPackedConversion(b.getF16Type(), b.getF64Type());
  case XED_ICLASS_VCVTPH2PSX:
  case XED_ICLASS_VCVTPH2PS:
    return liftPackedConversion(b.getF16Type(), b.getF32Type());
  case XED_ICLASS_VCVTPH2QQ:
    return liftPackedConversion(b.getF16Type(), b.getI64Type());
  case XED_ICLASS_VCVTPH2UDQ:
    return liftPackedConversion(b.getF16Type(), b.getI32Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPH2UQQ:
    return liftPackedConversion(b.getF16Type(), b.getI64Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPH2UW:
    return liftPackedConversion(b.getF16Type(), b.getI16Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPH2W:
    return liftPackedConversion(b.getF16Type(), b.getI16Type());
  case XED_ICLASS_VCVTPS2PHX:
  case XED_ICLASS_VCVTPS2PH:
    return liftPackedConversion(b.getF32Type(), b.getF16Type());
  case XED_ICLASS_VCVTPS2QQ:
    return liftPackedConversion(b.getF32Type(), b.getI64Type());
  case XED_ICLASS_VCVTPS2UDQ:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTPS2UQQ:
    return liftPackedConversion(b.getF32Type(), b.getI64Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTQQ2PD:
    return liftPackedConversion(b.getI64Type(), b.getF64Type());
  case XED_ICLASS_VCVTQQ2PH:
    return liftPackedConversion(b.getI64Type(), b.getF16Type());
  case XED_ICLASS_VCVTQQ2PS:
    return liftPackedConversion(b.getI64Type(), b.getF32Type());
  case XED_ICLASS_VCVTTPD2QQ:
    return liftPackedConversion(b.getF64Type(), b.getI64Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_VCVTTPD2UDQ:
    return liftPackedConversion(b.getF64Type(), b.getI32Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPD2UQQ:
    return liftPackedConversion(b.getF64Type(), b.getI64Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPH2DQ:
    return liftPackedConversion(b.getF16Type(), b.getI32Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_VCVTTPH2QQ:
    return liftPackedConversion(b.getF16Type(), b.getI64Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_VCVTTPH2UDQ:
    return liftPackedConversion(b.getF16Type(), b.getI32Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPH2UQQ:
    return liftPackedConversion(b.getF16Type(), b.getI64Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPH2UW:
    return liftPackedConversion(b.getF16Type(), b.getI16Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPH2W:
    return liftPackedConversion(b.getF16Type(), b.getI16Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_VCVTTPS2QQ:
    return liftPackedConversion(b.getF32Type(), b.getI64Type(),
                                Conversion::TruncSigned);
  case XED_ICLASS_VCVTTPS2UDQ:
    return liftPackedConversion(b.getF32Type(), b.getI32Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTTPS2UQQ:
    return liftPackedConversion(b.getF32Type(), b.getI64Type(),
                                Conversion::TruncUnsigned);
  case XED_ICLASS_VCVTUDQ2PD:
    return liftPackedConversion(b.getI32Type(), b.getF64Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUDQ2PH:
    return liftPackedConversion(b.getI32Type(), b.getF16Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUDQ2PS:
    return liftPackedConversion(b.getI32Type(), b.getF32Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUQQ2PD:
    return liftPackedConversion(b.getI64Type(), b.getF64Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUQQ2PH:
    return liftPackedConversion(b.getI64Type(), b.getF16Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUQQ2PS:
    return liftPackedConversion(b.getI64Type(), b.getF32Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTUW2PH:
    return liftPackedConversion(b.getI16Type(), b.getF16Type(),
                                Conversion::Unsigned);
  case XED_ICLASS_VCVTW2PH:
    return liftPackedConversion(b.getI16Type(), b.getF16Type());
  case XED_ICLASS_V4FMADDPS:
  case XED_ICLASS_V4FMADDSS:
    return liftFourFMA(/*subtract=*/false);
  case XED_ICLASS_V4FNMADDPS:
  case XED_ICLASS_V4FNMADDSS:
    return liftFourFMA(/*subtract=*/true);
  case XED_ICLASS_VFMADD132BF16:
  case XED_ICLASS_VFMADD132SH:
  case XED_ICLASS_VFMADD132PH:
  case XED_ICLASS_VFMADD132SS:
  case XED_ICLASS_VFMADD132PS:
  case XED_ICLASS_VFMADD132SD:
  case XED_ICLASS_VFMADD132PD:
    return liftFMA(FMAKind::Add, 0, 2, 1);
  case XED_ICLASS_VFMADD213BF16:
  case XED_ICLASS_VFMADD213SH:
  case XED_ICLASS_VFMADD213PH:
  case XED_ICLASS_VFMADD213SS:
  case XED_ICLASS_VFMADD213PS:
  case XED_ICLASS_VFMADD213SD:
  case XED_ICLASS_VFMADD213PD:
    return liftFMA(FMAKind::Add, 1, 0, 2);
  case XED_ICLASS_VFMADD231BF16:
  case XED_ICLASS_VFMADD231SH:
  case XED_ICLASS_VFMADD231PH:
  case XED_ICLASS_VFMADD231SS:
  case XED_ICLASS_VFMADD231PS:
  case XED_ICLASS_VFMADD231SD:
  case XED_ICLASS_VFMADD231PD:
    return liftFMA(FMAKind::Add, 1, 2, 0);
  case XED_ICLASS_VFMADDSS:
  case XED_ICLASS_VFMADDPS:
  case XED_ICLASS_VFMADDSD:
  case XED_ICLASS_VFMADDPD:
    return liftFMA(FMAKind::Add, 0, 1, 2);
  case XED_ICLASS_VFMSUB132BF16:
  case XED_ICLASS_VFMSUB132SH:
  case XED_ICLASS_VFMSUB132PH:
  case XED_ICLASS_VFMSUB132SS:
  case XED_ICLASS_VFMSUB132PS:
  case XED_ICLASS_VFMSUB132SD:
  case XED_ICLASS_VFMSUB132PD:
    return liftFMA(FMAKind::Sub, 0, 2, 1);
  case XED_ICLASS_VFMSUB213BF16:
  case XED_ICLASS_VFMSUB213SH:
  case XED_ICLASS_VFMSUB213PH:
  case XED_ICLASS_VFMSUB213SS:
  case XED_ICLASS_VFMSUB213PS:
  case XED_ICLASS_VFMSUB213SD:
  case XED_ICLASS_VFMSUB213PD:
    return liftFMA(FMAKind::Sub, 1, 0, 2);
  case XED_ICLASS_VFMSUB231BF16:
  case XED_ICLASS_VFMSUB231SH:
  case XED_ICLASS_VFMSUB231PH:
  case XED_ICLASS_VFMSUB231SS:
  case XED_ICLASS_VFMSUB231PS:
  case XED_ICLASS_VFMSUB231SD:
  case XED_ICLASS_VFMSUB231PD:
    return liftFMA(FMAKind::Sub, 1, 2, 0);
  case XED_ICLASS_VFMSUBSS:
  case XED_ICLASS_VFMSUBPS:
  case XED_ICLASS_VFMSUBSD:
  case XED_ICLASS_VFMSUBPD:
    return liftFMA(FMAKind::Sub, 0, 1, 2);
  case XED_ICLASS_VFNMADD132BF16:
  case XED_ICLASS_VFNMADD132SH:
  case XED_ICLASS_VFNMADD132PH:
  case XED_ICLASS_VFNMADD132SS:
  case XED_ICLASS_VFNMADD132PS:
  case XED_ICLASS_VFNMADD132SD:
  case XED_ICLASS_VFNMADD132PD:
    return liftFMA(FMAKind::NegAdd, 0, 2, 1);
  case XED_ICLASS_VFNMADD213BF16:
  case XED_ICLASS_VFNMADD213SH:
  case XED_ICLASS_VFNMADD213PH:
  case XED_ICLASS_VFNMADD213SS:
  case XED_ICLASS_VFNMADD213PS:
  case XED_ICLASS_VFNMADD213SD:
  case XED_ICLASS_VFNMADD213PD:
    return liftFMA(FMAKind::NegAdd, 1, 0, 2);
  case XED_ICLASS_VFNMADD231BF16:
  case XED_ICLASS_VFNMADD231SH:
  case XED_ICLASS_VFNMADD231PH:
  case XED_ICLASS_VFNMADD231SS:
  case XED_ICLASS_VFNMADD231PS:
  case XED_ICLASS_VFNMADD231SD:
  case XED_ICLASS_VFNMADD231PD:
    return liftFMA(FMAKind::NegAdd, 1, 2, 0);
  case XED_ICLASS_VFNMADDSS:
  case XED_ICLASS_VFNMADDPS:
  case XED_ICLASS_VFNMADDSD:
  case XED_ICLASS_VFNMADDPD:
    return liftFMA(FMAKind::NegAdd, 0, 1, 2);
  case XED_ICLASS_VFNMSUB132BF16:
  case XED_ICLASS_VFNMSUB132SH:
  case XED_ICLASS_VFNMSUB132PH:
  case XED_ICLASS_VFNMSUB132SS:
  case XED_ICLASS_VFNMSUB132PS:
  case XED_ICLASS_VFNMSUB132SD:
  case XED_ICLASS_VFNMSUB132PD:
    return liftFMA(FMAKind::NegSub, 0, 2, 1);
  case XED_ICLASS_VFNMSUB213BF16:
  case XED_ICLASS_VFNMSUB213SH:
  case XED_ICLASS_VFNMSUB213PH:
  case XED_ICLASS_VFNMSUB213SS:
  case XED_ICLASS_VFNMSUB213PS:
  case XED_ICLASS_VFNMSUB213SD:
  case XED_ICLASS_VFNMSUB213PD:
    return liftFMA(FMAKind::NegSub, 1, 0, 2);
  case XED_ICLASS_VFNMSUB231BF16:
  case XED_ICLASS_VFNMSUB231SH:
  case XED_ICLASS_VFNMSUB231PH:
  case XED_ICLASS_VFNMSUB231SS:
  case XED_ICLASS_VFNMSUB231PS:
  case XED_ICLASS_VFNMSUB231SD:
  case XED_ICLASS_VFNMSUB231PD:
    return liftFMA(FMAKind::NegSub, 1, 2, 0);
  case XED_ICLASS_VFNMSUBSS:
  case XED_ICLASS_VFNMSUBPS:
  case XED_ICLASS_VFNMSUBSD:
  case XED_ICLASS_VFNMSUBPD:
    return liftFMA(FMAKind::NegSub, 0, 1, 2);
  case XED_ICLASS_VFMADDSUB132PH:
  case XED_ICLASS_VFMADDSUB132PS:
  case XED_ICLASS_VFMADDSUB132PD:
    return liftFMA(FMAKind::AddSub, 0, 2, 1);
  case XED_ICLASS_VFMADDSUB213PH:
  case XED_ICLASS_VFMADDSUB213PS:
  case XED_ICLASS_VFMADDSUB213PD:
    return liftFMA(FMAKind::AddSub, 1, 0, 2);
  case XED_ICLASS_VFMADDSUB231PH:
  case XED_ICLASS_VFMADDSUB231PS:
  case XED_ICLASS_VFMADDSUB231PD:
    return liftFMA(FMAKind::AddSub, 1, 2, 0);
  case XED_ICLASS_VFMADDSUBPS:
  case XED_ICLASS_VFMADDSUBPD:
    return liftFMA(FMAKind::AddSub, 0, 1, 2);
  case XED_ICLASS_VFMSUBADD132PH:
  case XED_ICLASS_VFMSUBADD132PS:
  case XED_ICLASS_VFMSUBADD132PD:
    return liftFMA(FMAKind::SubAdd, 0, 2, 1);
  case XED_ICLASS_VFMSUBADD213PH:
  case XED_ICLASS_VFMSUBADD213PS:
  case XED_ICLASS_VFMSUBADD213PD:
    return liftFMA(FMAKind::SubAdd, 1, 0, 2);
  case XED_ICLASS_VFMSUBADD231PH:
  case XED_ICLASS_VFMSUBADD231PS:
  case XED_ICLASS_VFMSUBADD231PD:
    return liftFMA(FMAKind::SubAdd, 1, 2, 0);
  case XED_ICLASS_VFMSUBADDPS:
  case XED_ICLASS_VFMSUBADDPD:
    return liftFMA(FMAKind::SubAdd, 0, 1, 2);
  case XED_ICLASS_PFADD:
  case XED_ICLASS_ADDSS:
  case XED_ICLASS_ADDPS:
  case XED_ICLASS_ADDSD:
  case XED_ICLASS_ADDPD:
  case XED_ICLASS_VADDBF16:
  case XED_ICLASS_VADDSH:
  case XED_ICLASS_VADDPH:
  case XED_ICLASS_VADDSS:
  case XED_ICLASS_VADDPS:
  case XED_ICLASS_VADDSD:
  case XED_ICLASS_VADDPD:
    return writeFloatResult(
        b.add(readOperand(0), readOperand(1), getRoundingMode()));
  case XED_ICLASS_PFSUBR:
    return writeFloatResult(b.sub(readOperand(1), readOperand(0)));
  case XED_ICLASS_PFSUB:
  case XED_ICLASS_SUBSS:
  case XED_ICLASS_SUBPS:
  case XED_ICLASS_SUBSD:
  case XED_ICLASS_SUBPD:
  case XED_ICLASS_VSUBBF16:
  case XED_ICLASS_VSUBSH:
  case XED_ICLASS_VSUBPH:
  case XED_ICLASS_VSUBSS:
  case XED_ICLASS_VSUBPS:
  case XED_ICLASS_VSUBSD:
  case XED_ICLASS_VSUBPD:
    return writeFloatResult(
        b.sub(readOperand(0), readOperand(1), getRoundingMode()));
  case XED_ICLASS_PFRCP:
    return lift3DNowEstimate(/*squareRoot=*/false);
  case XED_ICLASS_PFRSQRT:
    return lift3DNowEstimate(/*squareRoot=*/true);
  case XED_ICLASS_PFRCPIT1:
    return lift3DNowIteration(/*squareRoot=*/false);
  case XED_ICLASS_PFRSQIT1:
    return lift3DNowIteration(/*squareRoot=*/true);
  case XED_ICLASS_PFRCPIT2:
  case XED_ICLASS_PFMUL:
  case XED_ICLASS_MULSS:
  case XED_ICLASS_MULPS:
  case XED_ICLASS_MULSD:
  case XED_ICLASS_MULPD:
  case XED_ICLASS_VMULBF16:
  case XED_ICLASS_VMULSH:
  case XED_ICLASS_VMULPH:
  case XED_ICLASS_VMULSS:
  case XED_ICLASS_VMULPS:
  case XED_ICLASS_VMULSD:
  case XED_ICLASS_VMULPD:
    return writeFloatResult(
        b.mul(readOperand(0), readOperand(1), getRoundingMode()));
  case XED_ICLASS_DIVSS:
  case XED_ICLASS_DIVPS:
  case XED_ICLASS_DIVSD:
  case XED_ICLASS_DIVPD:
  case XED_ICLASS_VDIVBF16:
  case XED_ICLASS_VDIVSH:
  case XED_ICLASS_VDIVPH:
  case XED_ICLASS_VDIVSS:
  case XED_ICLASS_VDIVPS:
  case XED_ICLASS_VDIVSD:
  case XED_ICLASS_VDIVPD:
    return writeFloatResult(
        b.div(readOperand(0), readOperand(1), getRoundingMode()));
  case XED_ICLASS_ROUNDPS:
  case XED_ICLASS_ROUNDPD:
  case XED_ICLASS_ROUNDSS:
  case XED_ICLASS_ROUNDSD:
  case XED_ICLASS_VROUNDPS:
  case XED_ICLASS_VROUNDPD:
  case XED_ICLASS_VROUNDSS:
  case XED_ICLASS_VROUNDSD:
    return liftRound(RoundKind::Integral);
  case XED_ICLASS_VRNDSCALEBF16:
  case XED_ICLASS_VRNDSCALEPH:
  case XED_ICLASS_VRNDSCALEPS:
  case XED_ICLASS_VRNDSCALEPD:
  case XED_ICLASS_VRNDSCALESH:
  case XED_ICLASS_VRNDSCALESS:
  case XED_ICLASS_VRNDSCALESD:
    return liftRound(RoundKind::Scaled);
  case XED_ICLASS_VREDUCEBF16:
  case XED_ICLASS_VREDUCEPH:
  case XED_ICLASS_VREDUCEPS:
  case XED_ICLASS_VREDUCEPD:
  case XED_ICLASS_VREDUCESH:
  case XED_ICLASS_VREDUCESS:
  case XED_ICLASS_VREDUCESD:
    return liftRound(RoundKind::Reduce);
  case XED_ICLASS_VFRCZPS:
  case XED_ICLASS_VFRCZPD:
  case XED_ICLASS_VFRCZSS:
  case XED_ICLASS_VFRCZSD: {
    // Truncate toward zero without raising inexact. The subtraction is
    // exact, but MXCSR still determines the sign of a zero difference.
    Value input = readOperand(0);
    Value integral = b.nearbyint(input, b.constant(b.getI2Type(), 3));
    return writeFloatResult(b.sub(input, integral, getRoundingMode()));
  }
  case XED_ICLASS_RCPPS:
  case XED_ICLASS_RCPSS:
  case XED_ICLASS_VRCPPS:
  case XED_ICLASS_VRCPSS:
    return liftEstimate(EstimateKind::Rcp, b.getAttr<x86::SSEEstimateAttr>());
  case XED_ICLASS_RSQRTPS:
  case XED_ICLASS_RSQRTSS:
  case XED_ICLASS_VRSQRTPS:
  case XED_ICLASS_VRSQRTSS:
    return liftEstimate(EstimateKind::Rsqrt, b.getAttr<x86::SSEEstimateAttr>());
  case XED_ICLASS_VRCP14PS:
  case XED_ICLASS_VRCP14PD:
  case XED_ICLASS_VRCP14SS:
  case XED_ICLASS_VRCP14SD:
  case XED_ICLASS_VRCPPH:
  case XED_ICLASS_VRCPSH:
  case XED_ICLASS_VRCPBF16:
    return liftEstimate(EstimateKind::Rcp, b.getAttr<x86::Estimate14Attr>());
  case XED_ICLASS_VRCP28PS:
  case XED_ICLASS_VRCP28PD:
  case XED_ICLASS_VRCP28SS:
  case XED_ICLASS_VRCP28SD:
    return liftEstimate(EstimateKind::Rcp, b.getAttr<x86::Estimate28Attr>());
  case XED_ICLASS_VRSQRT14PS:
  case XED_ICLASS_VRSQRT14PD:
  case XED_ICLASS_VRSQRT14SS:
  case XED_ICLASS_VRSQRT14SD:
  case XED_ICLASS_VRSQRTPH:
  case XED_ICLASS_VRSQRTSH:
  case XED_ICLASS_VRSQRTBF16:
    return liftEstimate(EstimateKind::Rsqrt, b.getAttr<x86::Estimate14Attr>());
  case XED_ICLASS_VRSQRT28PS:
  case XED_ICLASS_VRSQRT28PD:
  case XED_ICLASS_VRSQRT28SS:
  case XED_ICLASS_VRSQRT28SD:
    return liftEstimate(EstimateKind::Rsqrt, b.getAttr<x86::Estimate28Attr>());
  case XED_ICLASS_VEXP2PD:
  case XED_ICLASS_VEXP2PS:
    return liftEstimate(EstimateKind::Exp2, b.getAttr<x86::Estimate23Attr>());
  case XED_ICLASS_SQRTSS:
  case XED_ICLASS_SQRTPS:
  case XED_ICLASS_SQRTSD:
  case XED_ICLASS_SQRTPD:
  case XED_ICLASS_VSQRTBF16:
  case XED_ICLASS_VSQRTSH:
  case XED_ICLASS_VSQRTPH:
  case XED_ICLASS_VSQRTSS:
  case XED_ICLASS_VSQRTPS:
  case XED_ICLASS_VSQRTSD:
  case XED_ICLASS_VSQRTPD:
    return writeFloatResult(
        b.sqrt(readOperand(operands.inputs.size() - 1), getRoundingMode()));
  case XED_ICLASS_DIV:
    return liftDivide(/*isSigned=*/false);
  case XED_ICLASS_IDIV:
    return liftDivide(/*isSigned=*/true);
  case XED_ICLASS_MUL:
  case XED_ICLASS_IMUL:
  case XED_ICLASS_MULX:
    return liftMultiply();
  case XED_ICLASS_ADC_LOCK:
  case XED_ICLASS_ADC:
  case XED_ICLASS_ADCX:
  case XED_ICLASS_ADOX:
  case XED_ICLASS_SBB_LOCK:
  case XED_ICLASS_SBB: {
    FlagConditionAttrInterface predicate = b.getAttr<x86::BelowAttr>();
    if (inst.getIClass() == XED_ICLASS_ADOX)
      predicate = b.getAttr<x86::OverflowAttr>();
    auto carry = stream.getCondition(b, predicate);
    if (failed(carry))
      return b.emitError("cannot resolve carry for ") << inst.getIFormName();
    Value lhs = readOperand(0), rhs = readOperand(1);
    if (inst.getIClass() == XED_ICLASS_SBB ||
        inst.getIClass() == XED_ICLASS_SBB_LOCK)
      return writeOperand(0, b.subBorrow(lhs, rhs, *carry, flags));
    return writeOperand(0, b.addCarry(lhs, rhs, *carry, flags));
  }
  case XED_ICLASS_PADDB:
  case XED_ICLASS_PADDW:
  case XED_ICLASS_PADDD:
  case XED_ICLASS_PADDQ:
  case XED_ICLASS_VPADDB:
  case XED_ICLASS_VPADDW:
  case XED_ICLASS_VPADDD:
  case XED_ICLASS_VPADDQ:
  case XED_ICLASS_KADDB:
  case XED_ICLASS_KADDW:
  case XED_ICLASS_KADDD:
  case XED_ICLASS_KADDQ:
  case XED_ICLASS_ADD_LOCK:
  case XED_ICLASS_AADD:
  case XED_ICLASS_ADD: {
    auto lhs = readOperand(0);
    auto rhs = readOperand(1);
    auto sum = b.add(lhs, rhs, flags);
    return writeOperand(0, sum);
  }
  case XED_ICLASS_PSUBB:
  case XED_ICLASS_PSUBW:
  case XED_ICLASS_PSUBD:
  case XED_ICLASS_PSUBQ:
  case XED_ICLASS_VPSUBB:
  case XED_ICLASS_VPSUBW:
  case XED_ICLASS_VPSUBD:
  case XED_ICLASS_VPSUBQ:
  case XED_ICLASS_SUB_LOCK:
    return writeOperand(0, b.sub(readOperand(0), readOperand(1), flags));
  case XED_ICLASS_SUB:
  case XED_ICLASS_XOR: {
    Value lhs, rhs;
    // Both the result and the defined flags of a self-subtract or self-XOR
    // are independent of the old bits. Keep the flag producer without
    // introducing a spurious read of a possible incoming argument.
    auto *source = std::get_if<Operands::Storage>(&operands.inputs[0]);
    if (source && isa<Value>(*source) &&
        operands.inputs[0] == operands.inputs[1]) {
      lhs = rhs = b.constant(cast<Value>(*source).getType(), 0);
    } else {
      lhs = readOperand(0);
      rhs = readOperand(1);
    }
    if (inst.getIClass() == XED_ICLASS_SUB)
      return writeOperand(0, b.sub(lhs, rhs, flags));
    return writeOperand(0, b.bitXor(lhs, rhs, flags));
  }
  case XED_ICLASS_KANDB:
  case XED_ICLASS_KANDW:
  case XED_ICLASS_KANDD:
  case XED_ICLASS_KANDQ:
  case XED_ICLASS_AND_LOCK:
  case XED_ICLASS_AAND:
  case XED_ICLASS_AND:
  case XED_ICLASS_PAND:
  case XED_ICLASS_ANDPS:
  case XED_ICLASS_ANDPD:
  case XED_ICLASS_VPAND:
  case XED_ICLASS_VPANDD:
  case XED_ICLASS_VPANDQ:
  case XED_ICLASS_VANDPS:
  case XED_ICLASS_VANDPD:
    return writeOperand(0, b.bitAnd(readOperand(0), readOperand(1), flags));
  case XED_ICLASS_KORB:
  case XED_ICLASS_KORW:
  case XED_ICLASS_KORD:
  case XED_ICLASS_KORQ:
  case XED_ICLASS_OR_LOCK:
  case XED_ICLASS_AOR:
  case XED_ICLASS_OR:
  case XED_ICLASS_POR:
  case XED_ICLASS_ORPS:
  case XED_ICLASS_ORPD:
  case XED_ICLASS_VPOR:
  case XED_ICLASS_VPORD:
  case XED_ICLASS_VPORQ:
  case XED_ICLASS_VORPS:
  case XED_ICLASS_VORPD:
    return writeOperand(0, b.bitOr(readOperand(0), readOperand(1), flags));
  case XED_ICLASS_KXORB:
  case XED_ICLASS_KXORW:
  case XED_ICLASS_KXORD:
  case XED_ICLASS_KXORQ:
  case XED_ICLASS_XOR_LOCK:
  case XED_ICLASS_AXOR:
  case XED_ICLASS_PXOR:
  case XED_ICLASS_XORPS:
  case XED_ICLASS_XORPD:
  case XED_ICLASS_VPXOR:
  case XED_ICLASS_VPXORD:
  case XED_ICLASS_VPXORQ:
  case XED_ICLASS_VXORPS:
  case XED_ICLASS_VXORPD:
    return writeOperand(0, b.bitXor(readOperand(0), readOperand(1), flags));
  case XED_ICLASS_KUNPCKBW:
  case XED_ICLASS_KUNPCKWD:
  case XED_ICLASS_KUNPCKDQ: {
    // Concatenate the low halves of the sources, first source on top.
    unsigned width = operands.maskType.getWidth();
    IntegerType type = b.getIntegerType(2 * width);
    Value high = b.zext(type, readOperand(0));
    Value low = b.zext(type, readOperand(1));
    return writeOperand(0, b.bitOr(b.shl(high, b.constant(type, width)), low));
  }
  case XED_ICLASS_KANDNB:
  case XED_ICLASS_KANDNW:
  case XED_ICLASS_KANDND:
  case XED_ICLASS_KANDNQ:
  case XED_ICLASS_ANDN:
  case XED_ICLASS_PANDN:
  case XED_ICLASS_ANDNPS:
  case XED_ICLASS_ANDNPD:
  case XED_ICLASS_VPANDN:
  case XED_ICLASS_VPANDND:
  case XED_ICLASS_VPANDNQ:
  case XED_ICLASS_VANDNPS:
  case XED_ICLASS_VANDNPD: {
    Value lhs = readOperand(0);
    Value inverted = b.bitXor(lhs, b.constant(lhs.getType(), -1));
    return writeOperand(0, b.bitAnd(inverted, readOperand(1), flags));
  }
  case XED_ICLASS_KXNORB:
  case XED_ICLASS_KXNORW:
  case XED_ICLASS_KXNORD:
  case XED_ICLASS_KXNORQ: {
    Value bits = b.bitXor(readOperand(0), readOperand(1));
    return writeOperand(0, b.bitXor(bits, b.constant(bits.getType(), -1)));
  }
  case XED_ICLASS_KNOTB:
  case XED_ICLASS_KNOTW:
  case XED_ICLASS_KNOTD:
  case XED_ICLASS_KNOTQ:
  case XED_ICLASS_NOT_LOCK:
  case XED_ICLASS_NOT: {
    Value input = readOperand(0);
    return writeOperand(0, b.bitXor(input, b.constant(input.getType(), -1)));
  }
  case XED_ICLASS_NEG_LOCK:
  case XED_ICLASS_NEG:
    return writeOperand(0, b.sub(0, readOperand(0), flags));
  case XED_ICLASS_BLSI:
  case XED_ICLASS_BLSR:
  case XED_ICLASS_BLSMSK:
  case XED_ICLASS_BLSFILL:
  case XED_ICLASS_BLSIC:
  case XED_ICLASS_TZMSK:
  case XED_ICLASS_BLCFILL:
  case XED_ICLASS_BLCI:
  case XED_ICLASS_BLCIC:
  case XED_ICLASS_BLCMSK:
  case XED_ICLASS_BLCS:
  case XED_ICLASS_T1MSKC:
    return liftTrailingBits();
  case XED_ICLASS_PDEP:
    return liftParallelBits(/*deposit=*/true);
  case XED_ICLASS_PEXT:
    return liftParallelBits(/*deposit=*/false);
  case XED_ICLASS_BZHI: {
    auto [carry, resultFlags] = splitCarry(flags);
    Value input = readOperand(0);
    Type type = input.getType();
    Value index = b.bitAnd(readOperand(1), b.constant(type, 255));
    // At or beyond the word width the shift yields zero. Subtracting
    // one then preserves the whole input and sets CF through the borrow.
    Value mask = b.sub(b.shl(b.constant(type, 1), index), 1, carry);
    return writeOperand(0, b.bitAnd(input, mask, resultFlags));
  }
  case XED_ICLASS_BEXTR:
  case XED_ICLASS_BEXTR_XOP:
    return liftBitExtract();
  case XED_ICLASS_BT:
  case XED_ICLASS_BTC:
  case XED_ICLASS_BTC_LOCK:
  case XED_ICLASS_BTR:
  case XED_ICLASS_BTR_LOCK:
  case XED_ICLASS_BTS:
  case XED_ICLASS_BTS_LOCK:
    return liftBitTest();
  case XED_ICLASS_VTESTPS:
    return liftVectorTest(32);
  case XED_ICLASS_VTESTPD:
    return liftVectorTest(64);
  case XED_ICLASS_PTEST:
  case XED_ICLASS_VPTEST:
  case XED_ICLASS_KTESTB:
  case XED_ICLASS_KTESTW:
  case XED_ICLASS_KTESTD:
  case XED_ICLASS_KTESTQ:
    return b
        .bitAnd(readOperand(0), readOperand(1),
                b.getAttr<x86::MaskTestFlagsAttr>())
        .getInstruction();
  case XED_ICLASS_KORTESTB:
  case XED_ICLASS_KORTESTW:
  case XED_ICLASS_KORTESTD:
  case XED_ICLASS_KORTESTQ:
    return b
        .bitOr(readOperand(0), readOperand(1),
               b.getAttr<x86::MaskTestFlagsAttr>())
        .getInstruction();
  case XED_ICLASS_CTESTO:
  case XED_ICLASS_CTESTNO:
  case XED_ICLASS_CTESTB:
  case XED_ICLASS_CTESTNB:
  case XED_ICLASS_CTESTZ:
  case XED_ICLASS_CTESTNZ:
  case XED_ICLASS_CTESTBE:
  case XED_ICLASS_CTESTNBE:
  case XED_ICLASS_CTESTS:
  case XED_ICLASS_CTESTNS:
  case XED_ICLASS_CTESTF:
  case XED_ICLASS_CTESTL:
  case XED_ICLASS_CTESTNL:
  case XED_ICLASS_CTESTLE:
  case XED_ICLASS_CTESTNLE:
    return liftConditionalCompare(/*test=*/true);
  case XED_ICLASS_CTESTT:
  case XED_ICLASS_TEST:
    return b.bitAnd(readOperand(0), readOperand(1), flags).getInstruction();
  case XED_ICLASS_PADDSB:
  case XED_ICLASS_PADDSW:
  case XED_ICLASS_VPADDSB:
  case XED_ICLASS_VPADDSW:
    return liftSaturating(/*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_PADDUSB:
  case XED_ICLASS_PADDUSW:
  case XED_ICLASS_VPADDUSB:
  case XED_ICLASS_VPADDUSW:
    return liftSaturating(/*isSigned=*/false, /*subtract=*/false);
  case XED_ICLASS_PSUBSB:
  case XED_ICLASS_PSUBSW:
  case XED_ICLASS_VPSUBSB:
  case XED_ICLASS_VPSUBSW:
    return liftSaturating(/*isSigned=*/true, /*subtract=*/true);
  case XED_ICLASS_PSUBUSB:
  case XED_ICLASS_PSUBUSW:
  case XED_ICLASS_VPSUBUSB:
  case XED_ICLASS_VPSUBUSW:
    return liftSaturating(/*isSigned=*/false, /*subtract=*/true);
  case XED_ICLASS_BSF:
  case XED_ICLASS_BSR: {
    Value input = readOperand(0);
    auto type = cast<IntegerType>(input.getType());
    Value index;
    if (inst.getIClass() == XED_ICLASS_BSF)
      index = b.cttz(input, flags);
    else
      index = b.sub(type.getWidth() - 1, b.ctlz(input, flags));
    // Both scans leave the destination undefined for a zero source.
    Value empty = b.eq(input, b.constant(type, 0));
    return writeOperand(0, b.select(empty, b.unknown(type), index));
  }
  case XED_ICLASS_POPCNT:
  case XED_ICLASS_VPOPCNTB:
  case XED_ICLASS_VPOPCNTW:
  case XED_ICLASS_VPOPCNTD:
  case XED_ICLASS_VPOPCNTQ:
    return writeOperand(0, b.ctpop(readOperand(0), flags));
  case XED_ICLASS_LZCNT:
  case XED_ICLASS_VPLZCNTD:
  case XED_ICLASS_VPLZCNTQ:
    return writeOperand(0, b.ctlz(readOperand(0), flags));
  case XED_ICLASS_TZCNT:
    return writeOperand(0, b.cttz(readOperand(0), flags));
  case XED_ICLASS_SHLD:
  case XED_ICLASS_SHRD: {
    Value dst = readOperand(0), src = readOperand(1);
    Value count = readScalarShiftCount(cast<IntegerType>(dst.getType()), 2);
    Value shift = inst.getIClass() == XED_ICLASS_SHLD
                      ? Value(b.fshl(dst, src, count, flags))
                      : Value(b.fshr(src, dst, count, flags));
    return writeOperand(0, x86::getDoubleShiftResult(b, shift.getOwner()));
  }
  case XED_ICLASS_ROL:
  case XED_ICLASS_ROR:
  case XED_ICLASS_RCL:
  case XED_ICLASS_RCR: {
    Value input = readOperand(0);
    auto type = cast<IntegerType>(input.getType());
    Value count = readScalarShiftCount(type, 1);
    bool left = inst.getIClass() == XED_ICLASS_ROL ||
                inst.getIClass() == XED_ICLASS_RCL;
    bool throughCarry = inst.getIClass() == XED_ICLASS_RCL ||
                        inst.getIClass() == XED_ICLASS_RCR;
    if (throughCarry) {
      if (auto imm = count.getOwner<Constant>();
          imm && cast<IntegerAttr>(imm.getValue()).getValue().isZero())
        return writeOperand(0, input);
      auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
      if (failed(carry))
        return b.emitError("cannot resolve carry for ") << inst.getIFormName();

      // Include CF above the sign bit. The funnel shift reduces the masked
      // count modulo 9 or 17 for byte and word operands.
      auto wide = b.getIntegerType(type.getWidth() + 1);
      Value high =
          b.shl(b.zext(wide, *carry), b.constant(wide, type.getWidth()));
      input = b.bitOr(high, b.zext(wide, input));
      count = b.zext(wide, count);
    }
    Value result = left ? Value(b.fshl(input, input, count, flags))
                        : Value(b.fshr(input, input, count, flags));
    if (throughCarry)
      result = b.trunc(type, result);
    return writeOperand(0, result);
  }
  case XED_ICLASS_SHL:
  case XED_ICLASS_SHR:
  case XED_ICLASS_SAR: {
    Value input = readOperand(0);
    auto type = cast<IntegerType>(input.getType());
    Value count = readScalarShiftCount(type, 1);
    if (inst.getIClass() == XED_ICLASS_SHL)
      return writeOperand(0, b.shl(input, count, flags));
    if (inst.getIClass() == XED_ICLASS_SHR)
      return writeOperand(0, b.lshr(input, count, flags));
    return writeOperand(0, b.ashr(input, count, flags));
  }
  case XED_ICLASS_SHLX:
  case XED_ICLASS_SHRX:
  case XED_ICLASS_SARX: {
    Value input = readOperand(0);
    auto type = cast<IntegerType>(input.getType());
    Value count = getMaskedCount(1, type, type.getWidth());
    if (inst.getIClass() == XED_ICLASS_SHLX)
      return writeOperand(0, b.shl(input, count));
    if (inst.getIClass() == XED_ICLASS_SHRX)
      return writeOperand(0, b.lshr(input, count));
    return writeOperand(0, b.ashr(input, count));
  }
  // XOP uses a signed byte count. Reducing it modulo a power-of-two
  // element width turns a negative count into the equivalent left rotate.
  case XED_ICLASS_VPROTB:
  case XED_ICLASS_VPROTW:
  case XED_ICLASS_VPROTD:
  case XED_ICLASS_VPROTQ:
  case XED_ICLASS_VPROLD:
  case XED_ICLASS_VPROLQ:
  case XED_ICLASS_VPROLVD:
  case XED_ICLASS_VPROLVQ:
    return liftFunnelShift(/*left=*/true, /*rotate=*/true);
  case XED_ICLASS_RORX:
  case XED_ICLASS_VPRORD:
  case XED_ICLASS_VPRORQ:
  case XED_ICLASS_VPRORVD:
  case XED_ICLASS_VPRORVQ:
    return liftFunnelShift(/*left=*/false, /*rotate=*/true);
  case XED_ICLASS_VPSHLDW:
  case XED_ICLASS_VPSHLDD:
  case XED_ICLASS_VPSHLDQ:
  case XED_ICLASS_VPSHLDVW:
  case XED_ICLASS_VPSHLDVD:
  case XED_ICLASS_VPSHLDVQ:
    return liftFunnelShift(/*left=*/true, /*rotate=*/false);
  case XED_ICLASS_VPSHRDW:
  case XED_ICLASS_VPSHRDD:
  case XED_ICLASS_VPSHRDQ:
  case XED_ICLASS_VPSHRDVW:
  case XED_ICLASS_VPSHRDVD:
  case XED_ICLASS_VPSHRDVQ:
    return liftFunnelShift(/*left=*/false, /*rotate=*/false);
  case XED_ICLASS_VPSHAB:
  case XED_ICLASS_VPSHAW:
  case XED_ICLASS_VPSHAD:
  case XED_ICLASS_VPSHAQ:
    return liftSignedShift(/*arithmetic=*/true);
  case XED_ICLASS_VPSHLB:
  case XED_ICLASS_VPSHLW:
  case XED_ICLASS_VPSHLD:
  case XED_ICLASS_VPSHLQ:
    return liftSignedShift(/*arithmetic=*/false);
  case XED_ICLASS_PSLLW:
  case XED_ICLASS_PSLLD:
  case XED_ICLASS_PSLLQ:
  case XED_ICLASS_VPSLLW:
  case XED_ICLASS_VPSLLD:
  case XED_ICLASS_VPSLLQ:
  case XED_ICLASS_KSHIFTLB:
  case XED_ICLASS_KSHIFTLW:
  case XED_ICLASS_KSHIFTLD:
  case XED_ICLASS_KSHIFTLQ:
    return writeOperand(0, b.shl(readOperand(0), readShiftCount()));
  case XED_ICLASS_PSRLW:
  case XED_ICLASS_PSRLD:
  case XED_ICLASS_PSRLQ:
  case XED_ICLASS_VPSRLW:
  case XED_ICLASS_VPSRLD:
  case XED_ICLASS_VPSRLQ:
  case XED_ICLASS_KSHIFTRB:
  case XED_ICLASS_KSHIFTRW:
  case XED_ICLASS_KSHIFTRD:
  case XED_ICLASS_KSHIFTRQ:
    return writeOperand(0, b.lshr(readOperand(0), readShiftCount()));
  case XED_ICLASS_PSRAW:
  case XED_ICLASS_PSRAD:
  case XED_ICLASS_VPSRAW:
  case XED_ICLASS_VPSRAD:
  case XED_ICLASS_VPSRAQ:
    return writeOperand(0, b.ashr(readOperand(0), readShiftCount()));
  case XED_ICLASS_VPSLLVW:
  case XED_ICLASS_VPSLLVD:
  case XED_ICLASS_VPSLLVQ:
    return writeOperand(0, b.shl(readOperand(0), readOperand(1)));
  case XED_ICLASS_VPSRLVW:
  case XED_ICLASS_VPSRLVD:
  case XED_ICLASS_VPSRLVQ:
    return writeOperand(0, b.lshr(readOperand(0), readOperand(1)));
  case XED_ICLASS_VPSRAVW:
  case XED_ICLASS_VPSRAVD:
  case XED_ICLASS_VPSRAVQ:
    return writeOperand(0, b.ashr(readOperand(0), readOperand(1)));
  case XED_ICLASS_PSIGNB:
  case XED_ICLASS_PSIGNW:
  case XED_ICLASS_PSIGND:
  case XED_ICLASS_VPSIGNB:
  case XED_ICLASS_VPSIGNW:
  case XED_ICLASS_VPSIGND: {
    Value value = readOperand(0), sign = readOperand(1);
    Value zero = b.constant(operands.vectorType, 0);
    Value signedValue = b.select(b.slt(sign, zero), b.sub(zero, value), value);
    return writeOperand(0, b.select(b.eq(sign, zero), zero, signedValue));
  }
  case XED_ICLASS_VCOMISBF16:
    return liftScalarCompare(b.getBF16Type(), /*quiet=*/false,
                             /*enhanced=*/false);
  case XED_ICLASS_VCOMISH:
    return liftScalarCompare(b.getF16Type(), /*quiet=*/false,
                             /*enhanced=*/false);
  case XED_ICLASS_COMISS:
  case XED_ICLASS_VCOMISS:
    return liftScalarCompare(b.getF32Type(), /*quiet=*/false,
                             /*enhanced=*/false);
  case XED_ICLASS_COMISD:
  case XED_ICLASS_VCOMISD:
    return liftScalarCompare(b.getF64Type(), /*quiet=*/false,
                             /*enhanced=*/false);
  case XED_ICLASS_VUCOMISH:
    return liftScalarCompare(b.getF16Type(), /*quiet=*/true,
                             /*enhanced=*/false);
  case XED_ICLASS_UCOMISS:
  case XED_ICLASS_VUCOMISS:
    return liftScalarCompare(b.getF32Type(), /*quiet=*/true,
                             /*enhanced=*/false);
  case XED_ICLASS_UCOMISD:
  case XED_ICLASS_VUCOMISD:
    return liftScalarCompare(b.getF64Type(), /*quiet=*/true,
                             /*enhanced=*/false);
  case XED_ICLASS_VCOMXSH:
    return liftScalarCompare(b.getF16Type(), /*quiet=*/false,
                             /*enhanced=*/true);
  case XED_ICLASS_VCOMXSS:
    return liftScalarCompare(b.getF32Type(), /*quiet=*/false,
                             /*enhanced=*/true);
  case XED_ICLASS_VCOMXSD:
    return liftScalarCompare(b.getF64Type(), /*quiet=*/false,
                             /*enhanced=*/true);
  case XED_ICLASS_VUCOMXSH:
    return liftScalarCompare(b.getF16Type(), /*quiet=*/true, /*enhanced=*/true);
  case XED_ICLASS_VUCOMXSS:
    return liftScalarCompare(b.getF32Type(), /*quiet=*/true, /*enhanced=*/true);
  case XED_ICLASS_VUCOMXSD:
    return liftScalarCompare(b.getF64Type(), /*quiet=*/true, /*enhanced=*/true);
  case XED_ICLASS_PFCMPEQ:
    return liftFloatCompare(/*eq=*/0);
  case XED_ICLASS_PFCMPGE:
    return liftFloatCompare(/*ge=*/13);
  case XED_ICLASS_PFCMPGT:
    return liftFloatCompare(/*gt=*/14);
  case XED_ICLASS_CMPPS:
  case XED_ICLASS_CMPPD:
  case XED_ICLASS_CMPSS:
  case XED_ICLASS_CMPSD_XMM:
    return liftFloatCompare(*operands.getControlByte() & 7);
  case XED_ICLASS_VSCALEFBF16:
  case XED_ICLASS_VSCALEFPH:
  case XED_ICLASS_VSCALEFPS:
  case XED_ICLASS_VSCALEFPD:
  case XED_ICLASS_VSCALEFSH:
  case XED_ICLASS_VSCALEFSS:
  case XED_ICLASS_VSCALEFSD:
    return liftScale();
  case XED_ICLASS_VGETMANTBF16:
  case XED_ICLASS_VGETMANTPH:
  case XED_ICLASS_VGETMANTPS:
  case XED_ICLASS_VGETMANTPD:
  case XED_ICLASS_VGETMANTSH:
  case XED_ICLASS_VGETMANTSS:
  case XED_ICLASS_VGETMANTSD:
    return liftGetMantissa();
  case XED_ICLASS_VFIXUPIMMPS:
  case XED_ICLASS_VFIXUPIMMPD:
  case XED_ICLASS_VFIXUPIMMSS:
  case XED_ICLASS_VFIXUPIMMSD:
    return liftFixup();
  case XED_ICLASS_VGETEXPBF16:
  case XED_ICLASS_VGETEXPPH:
  case XED_ICLASS_VGETEXPPS:
  case XED_ICLASS_VGETEXPPD:
  case XED_ICLASS_VGETEXPSH:
  case XED_ICLASS_VGETEXPSS:
  case XED_ICLASS_VGETEXPSD:
    return liftGetExponent();
  case XED_ICLASS_VFPCLASSBF16:
  case XED_ICLASS_VFPCLASSPH:
  case XED_ICLASS_VFPCLASSPS:
  case XED_ICLASS_VFPCLASSPD:
  case XED_ICLASS_VFPCLASSSH:
  case XED_ICLASS_VFPCLASSSS:
  case XED_ICLASS_VFPCLASSSD:
    return liftFloatClass();
  case XED_ICLASS_VCMPBF16:
  case XED_ICLASS_VCMPPH:
  case XED_ICLASS_VCMPPS:
  case XED_ICLASS_VCMPPD:
  case XED_ICLASS_VCMPSH:
  case XED_ICLASS_VCMPSS:
  case XED_ICLASS_VCMPSD:
    return liftFloatCompare(*operands.getControlByte() & 31);
  case XED_ICLASS_VRANGEPD:
  case XED_ICLASS_VRANGEPS:
  case XED_ICLASS_VRANGESD:
  case XED_ICLASS_VRANGESS:
    return liftRange(/*minMax=*/false);
  case XED_ICLASS_VMINMAXBF16:
  case XED_ICLASS_VMINMAXPD:
  case XED_ICLASS_VMINMAXPH:
  case XED_ICLASS_VMINMAXPS:
  case XED_ICLASS_VMINMAXSD:
  case XED_ICLASS_VMINMAXSH:
  case XED_ICLASS_VMINMAXSS:
    return liftRange(/*minMax=*/true);
  case XED_ICLASS_PFMIN:
  case XED_ICLASS_MINPS:
  case XED_ICLASS_MINPD:
  case XED_ICLASS_MINSS:
  case XED_ICLASS_MINSD:
  case XED_ICLASS_VMINBF16:
  case XED_ICLASS_VMINPH:
  case XED_ICLASS_VMINPS:
  case XED_ICLASS_VMINPD:
  case XED_ICLASS_VMINSH:
  case XED_ICLASS_VMINSS:
  case XED_ICLASS_VMINSD: {
    Value lhs = prepareCompareOperand(readOperand(0));
    Value rhs = prepareCompareOperand(readOperand(1));
    // For ties (including signed zeros) and unordered comparisons, X86
    // returns the second operand unchanged.
    return writeOperand(0, b.select(b.lt(lhs, rhs), lhs, rhs));
  }
  case XED_ICLASS_PFMAX:
  case XED_ICLASS_MAXPS:
  case XED_ICLASS_MAXPD:
  case XED_ICLASS_MAXSS:
  case XED_ICLASS_MAXSD:
  case XED_ICLASS_VMAXBF16:
  case XED_ICLASS_VMAXPH:
  case XED_ICLASS_VMAXPS:
  case XED_ICLASS_VMAXPD:
  case XED_ICLASS_VMAXSH:
  case XED_ICLASS_VMAXSS:
  case XED_ICLASS_VMAXSD: {
    Value lhs = prepareCompareOperand(readOperand(0));
    Value rhs = prepareCompareOperand(readOperand(1));
    return writeOperand(0, b.select(b.lt(rhs, lhs), lhs, rhs));
  }
  case XED_ICLASS_PMINSB:
  case XED_ICLASS_PMINSW:
  case XED_ICLASS_PMINSD:
  case XED_ICLASS_VPMINSB:
  case XED_ICLASS_VPMINSW:
  case XED_ICLASS_VPMINSD:
  case XED_ICLASS_VPMINSQ: {
    Value lhs = readOperand(0), rhs = readOperand(1);
    Value smaller = b.slt(lhs, rhs);
    return writeOperand(0, b.select(smaller, lhs, rhs));
  }
  case XED_ICLASS_PMINUB:
  case XED_ICLASS_PMINUW:
  case XED_ICLASS_PMINUD:
  case XED_ICLASS_VPMINUB:
  case XED_ICLASS_VPMINUW:
  case XED_ICLASS_VPMINUD:
  case XED_ICLASS_VPMINUQ: {
    Value lhs = readOperand(0), rhs = readOperand(1);
    Value smaller = b.ult(lhs, rhs);
    return writeOperand(0, b.select(smaller, lhs, rhs));
  }
  case XED_ICLASS_PMAXSB:
  case XED_ICLASS_PMAXSW:
  case XED_ICLASS_PMAXSD:
  case XED_ICLASS_VPMAXSB:
  case XED_ICLASS_VPMAXSW:
  case XED_ICLASS_VPMAXSD:
  case XED_ICLASS_VPMAXSQ: {
    Value lhs = readOperand(0), rhs = readOperand(1);
    Value smaller = b.slt(lhs, rhs);
    return writeOperand(0, b.select(smaller, rhs, lhs));
  }
  case XED_ICLASS_PMAXUB:
  case XED_ICLASS_PMAXUW:
  case XED_ICLASS_PMAXUD:
  case XED_ICLASS_VPMAXUB:
  case XED_ICLASS_VPMAXUW:
  case XED_ICLASS_VPMAXUD:
  case XED_ICLASS_VPMAXUQ: {
    Value lhs = readOperand(0), rhs = readOperand(1);
    Value smaller = b.ult(lhs, rhs);
    return writeOperand(0, b.select(smaller, rhs, lhs));
  }
  case XED_ICLASS_PABSB:
  case XED_ICLASS_PABSW:
  case XED_ICLASS_PABSD:
  case XED_ICLASS_VPABSB:
  case XED_ICLASS_VPABSW:
  case XED_ICLASS_VPABSD:
  case XED_ICLASS_VPABSQ: {
    Value input = readOperand(0);
    Value zero = b.constant(input.getType(), 0);
    return writeOperand(
        0, b.select(b.slt(input, zero), b.sub(zero, input), input));
  }
  case XED_ICLASS_PCMPESTRI:
  case XED_ICLASS_PCMPESTRI64:
  case XED_ICLASS_PCMPESTRM:
  case XED_ICLASS_PCMPESTRM64:
  case XED_ICLASS_PCMPISTRI:
  case XED_ICLASS_PCMPISTRI64:
  case XED_ICLASS_PCMPISTRM:
  case XED_ICLASS_VPCMPESTRI:
  case XED_ICLASS_VPCMPESTRI64:
  case XED_ICLASS_VPCMPESTRM:
  case XED_ICLASS_VPCMPESTRM64:
  case XED_ICLASS_VPCMPISTRI:
  case XED_ICLASS_VPCMPISTRI64:
  case XED_ICLASS_VPCMPISTRM:
    return liftPackedStringCompare();
  case XED_ICLASS_PCMPEQB:
  case XED_ICLASS_PCMPEQW:
  case XED_ICLASS_PCMPEQD:
  case XED_ICLASS_PCMPEQQ:
  case XED_ICLASS_VPCMPEQB:
  case XED_ICLASS_VPCMPEQW:
  case XED_ICLASS_VPCMPEQD:
  case XED_ICLASS_VPCMPEQQ:
    return writeComparison(b.eq(readOperand(0), readOperand(1)));
  case XED_ICLASS_PCMPGTB:
  case XED_ICLASS_PCMPGTW:
  case XED_ICLASS_PCMPGTD:
  case XED_ICLASS_PCMPGTQ:
  case XED_ICLASS_VPCMPGTB:
  case XED_ICLASS_VPCMPGTW:
  case XED_ICLASS_VPCMPGTD:
  case XED_ICLASS_VPCMPGTQ:
    return writeComparison(b.slt(readOperand(1), readOperand(0)));
  case XED_ICLASS_VPCOMB:
  case XED_ICLASS_VPCOMW:
  case XED_ICLASS_VPCOMD:
  case XED_ICLASS_VPCOMQ:
    return liftPackedCompare(/*isSigned=*/true, /*xop=*/true);
  case XED_ICLASS_VPCOMUB:
  case XED_ICLASS_VPCOMUW:
  case XED_ICLASS_VPCOMUD:
  case XED_ICLASS_VPCOMUQ:
    return liftPackedCompare(/*isSigned=*/false, /*xop=*/true);
  case XED_ICLASS_VPCMPB:
  case XED_ICLASS_VPCMPW:
  case XED_ICLASS_VPCMPD:
  case XED_ICLASS_VPCMPQ:
    return liftPackedCompare(/*isSigned=*/true);
  case XED_ICLASS_VPCMPUB:
  case XED_ICLASS_VPCMPUW:
  case XED_ICLASS_VPCMPUD:
  case XED_ICLASS_VPCMPUQ:
    return liftPackedCompare(/*isSigned=*/false);
  case XED_ICLASS_VP2INTERSECTD:
  case XED_ICLASS_VP2INTERSECTQ:
    return liftIntersect();
  case XED_ICLASS_VPCONFLICTD:
  case XED_ICLASS_VPCONFLICTQ:
    return liftConflict();
  case XED_ICLASS_VPTESTMB:
  case XED_ICLASS_VPTESTMW:
  case XED_ICLASS_VPTESTMD:
  case XED_ICLASS_VPTESTMQ: {
    Value bits = b.bitAnd(readOperand(0), readOperand(1));
    return writeComparison(b.ult(b.constant(bits.getType(), 0), bits));
  }
  case XED_ICLASS_VPTESTNMB:
  case XED_ICLASS_VPTESTNMW:
  case XED_ICLASS_VPTESTNMD:
  case XED_ICLASS_VPTESTNMQ: {
    Value bits = b.bitAnd(readOperand(0), readOperand(1));
    return writeComparison(b.eq(bits, b.constant(bits.getType(), 0)));
  }
  case XED_ICLASS_BSWAP:
  case XED_ICLASS_MOVBE: {
    Value value = readOperand(0);
    auto type = cast<IntegerType>(value.getType());
    if (type.getWidth() == 16 && inst.getIClass() == XED_ICLASS_BSWAP)
      return writeOperand(0, b.unknown(type));
    unsigned count = type.getWidth() / 8;
    Value bytes = b.bitcast(b.getVectorType({count}, b.getI8Type()), value);
    SmallVector<int64_t, 8> indices;
    for (unsigned i = count; i; --i)
      indices.push_back(i - 1);
    Value reversed = b.create<vector::Shuffle>(bytes, bytes, indices);
    return writeOperand(0, b.bitcast(type, reversed));
  }
  case XED_ICLASS_CBW:
    return b.store(inst.arch->ax, b.sext(b.getI16Type(), b.load(inst.arch->al)))
        .getInstruction();
  case XED_ICLASS_CWDE:
    return b
        .store(inst.arch->eax, b.sext(b.getI32Type(), b.load(inst.arch->ax)))
        .getInstruction();
  case XED_ICLASS_CDQE:
    return b
        .store(inst.arch->rax, b.sext(b.getI64Type(), b.load(inst.arch->eax)))
        .getInstruction();
  case XED_ICLASS_CWD:
    return b
        .store(inst.arch->dx,
               b.ashr(b.load(inst.arch->ax), b.constant(b.getI16Type(), 15)))
        .getInstruction();
  case XED_ICLASS_CDQ:
    return b
        .store(inst.arch->edx,
               b.ashr(b.load(inst.arch->eax), b.constant(b.getI32Type(), 31)))
        .getInstruction();
  case XED_ICLASS_CQO:
    return b
        .store(inst.arch->rdx,
               b.ashr(b.load(inst.arch->rax), b.constant(b.getI64Type(), 63)))
        .getInstruction();
  case XED_ICLASS_CCMPO:
  case XED_ICLASS_CCMPNO:
  case XED_ICLASS_CCMPB:
  case XED_ICLASS_CCMPNB:
  case XED_ICLASS_CCMPZ:
  case XED_ICLASS_CCMPNZ:
  case XED_ICLASS_CCMPBE:
  case XED_ICLASS_CCMPNBE:
  case XED_ICLASS_CCMPS:
  case XED_ICLASS_CCMPNS:
  case XED_ICLASS_CCMPF:
  case XED_ICLASS_CCMPL:
  case XED_ICLASS_CCMPNL:
  case XED_ICLASS_CCMPLE:
  case XED_ICLASS_CCMPNLE:
    return liftConditionalCompare(/*test=*/false);
  case XED_ICLASS_CCMPT:
  case XED_ICLASS_CMP:
    return b.sub(readOperand(0), readOperand(1), flags).getInstruction();
  case XED_ICLASS_INC_LOCK:
  case XED_ICLASS_INC:
    return writeOperand(0, b.add(readOperand(0), 1, flags));
  case XED_ICLASS_DEC_LOCK:
  case XED_ICLASS_DEC:
    return writeOperand(0, b.sub(readOperand(0), 1, flags));
  case XED_ICLASS_VPHADDBW:
    return liftWideningReduction(8, 16, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUBW:
    return liftWideningReduction(8, 16, /*isSigned=*/false, /*subtract=*/false);
  case XED_ICLASS_VPHSUBBW:
    return liftWideningReduction(8, 16, /*isSigned=*/true, /*subtract=*/true);
  case XED_ICLASS_VPHADDBD:
    return liftWideningReduction(8, 32, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUBD:
    return liftWideningReduction(8, 32, /*isSigned=*/false, /*subtract=*/false);
  case XED_ICLASS_VPHADDBQ:
    return liftWideningReduction(8, 64, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUBQ:
    return liftWideningReduction(8, 64, /*isSigned=*/false, /*subtract=*/false);
  case XED_ICLASS_VPHADDWD:
    return liftWideningReduction(16, 32, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUWD:
    return liftWideningReduction(16, 32, /*isSigned=*/false,
                                 /*subtract=*/false);
  case XED_ICLASS_VPHSUBWD:
    return liftWideningReduction(16, 32, /*isSigned=*/true, /*subtract=*/true);
  case XED_ICLASS_VPHADDWQ:
    return liftWideningReduction(16, 64, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUWQ:
    return liftWideningReduction(16, 64, /*isSigned=*/false,
                                 /*subtract=*/false);
  case XED_ICLASS_VPHADDDQ:
    return liftWideningReduction(32, 64, /*isSigned=*/true, /*subtract=*/false);
  case XED_ICLASS_VPHADDUDQ:
    return liftWideningReduction(32, 64, /*isSigned=*/false,
                                 /*subtract=*/false);
  case XED_ICLASS_VPHSUBDQ:
    return liftWideningReduction(32, 64, /*isSigned=*/true, /*subtract=*/true);
  case XED_ICLASS_VPMACSWW:
    return liftMultiplyAccumulate(16, MACLanes::All, /*saturate=*/false);
  case XED_ICLASS_VPMACSSWW:
    return liftMultiplyAccumulate(16, MACLanes::All, /*saturate=*/true);
  case XED_ICLASS_VPMACSDD:
    return liftMultiplyAccumulate(32, MACLanes::All, /*saturate=*/false);
  case XED_ICLASS_VPMACSSDD:
    return liftMultiplyAccumulate(32, MACLanes::All, /*saturate=*/true);
  case XED_ICLASS_VPMACSWD:
    return liftMultiplyAccumulate(16, MACLanes::Odd, /*saturate=*/false);
  case XED_ICLASS_VPMACSSWD:
    return liftMultiplyAccumulate(16, MACLanes::Odd, /*saturate=*/true);
  case XED_ICLASS_VPMACSDQL:
    return liftMultiplyAccumulate(32, MACLanes::Even, /*saturate=*/false);
  case XED_ICLASS_VPMACSSDQL:
    return liftMultiplyAccumulate(32, MACLanes::Even, /*saturate=*/true);
  case XED_ICLASS_VPMACSDQH:
    return liftMultiplyAccumulate(32, MACLanes::Odd, /*saturate=*/false);
  case XED_ICLASS_VPMACSSDQH:
    return liftMultiplyAccumulate(32, MACLanes::Odd, /*saturate=*/true);
  case XED_ICLASS_VPMADCSWD:
    return liftMultiplyAccumulate(16, MACLanes::Pairs, /*saturate=*/false);
  case XED_ICLASS_VPMADCSSWD:
    return liftMultiplyAccumulate(16, MACLanes::Pairs, /*saturate=*/true);
  case XED_ICLASS_DPPD:
  case XED_ICLASS_VDPPD:
    return liftFloatDotProduct(b.getF64Type());
  case XED_ICLASS_DPPS:
  case XED_ICLASS_VDPPS:
    return liftFloatDotProduct(b.getF32Type());
  case XED_ICLASS_VPMADD52HUQ:
    return liftMultiplyAdd52(/*high=*/true);
  case XED_ICLASS_VPMADD52LUQ:
    return liftMultiplyAdd52(/*high=*/false);
  case XED_ICLASS_VP4DPWSSD:
    return liftFourDotProduct(/*saturate=*/false);
  case XED_ICLASS_VP4DPWSSDS:
    return liftFourDotProduct(/*saturate=*/true);
  case XED_ICLASS_VPDPBSSD:
    return liftDotProduct(8, /*lhsSigned=*/true, /*rhsSigned=*/true,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPBSSDS:
    return liftDotProduct(8, /*lhsSigned=*/true, /*rhsSigned=*/true,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPBSUD:
    return liftDotProduct(8, /*lhsSigned=*/true, /*rhsSigned=*/false,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPBSUDS:
    return liftDotProduct(8, /*lhsSigned=*/true, /*rhsSigned=*/false,
                          /*saturate=*/true);
  case XED_ICLASS_VDPBF16PS:
    return liftHalfDotProduct(b.getBF16Type());
  case XED_ICLASS_VDPPHPS:
    return liftHalfDotProduct(b.getF16Type());
  case XED_ICLASS_VPDPBUSD:
    return liftDotProduct(8, /*lhsSigned=*/false, /*rhsSigned=*/true,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPBUSDS:
    return liftDotProduct(8, /*lhsSigned=*/false, /*rhsSigned=*/true,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPBUUD:
    return liftDotProduct(8, /*lhsSigned=*/false, /*rhsSigned=*/false,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPBUUDS:
    return liftDotProduct(8, /*lhsSigned=*/false, /*rhsSigned=*/false,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPWSSD:
    return liftDotProduct(16, /*lhsSigned=*/true, /*rhsSigned=*/true,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPWSSDS:
    return liftDotProduct(16, /*lhsSigned=*/true, /*rhsSigned=*/true,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPWSUD:
    return liftDotProduct(16, /*lhsSigned=*/true, /*rhsSigned=*/false,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPWSUDS:
    return liftDotProduct(16, /*lhsSigned=*/true, /*rhsSigned=*/false,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPWUSD:
    return liftDotProduct(16, /*lhsSigned=*/false, /*rhsSigned=*/true,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPWUSDS:
    return liftDotProduct(16, /*lhsSigned=*/false, /*rhsSigned=*/true,
                          /*saturate=*/true);
  case XED_ICLASS_VPDPWUUD:
    return liftDotProduct(16, /*lhsSigned=*/false, /*rhsSigned=*/false,
                          /*saturate=*/false);
  case XED_ICLASS_VPDPWUUDS:
    return liftDotProduct(16, /*lhsSigned=*/false, /*rhsSigned=*/false,
                          /*saturate=*/true);
  case XED_ICLASS_PMADDUBSW:
  case XED_ICLASS_VPMADDUBSW:
    return liftMultiplyAdd(/*bytes=*/true);
  case XED_ICLASS_PMADDWD:
  case XED_ICLASS_VPMADDWD:
    return liftMultiplyAdd(/*bytes=*/false);
  case XED_ICLASS_ADDSUBPD:
  case XED_ICLASS_ADDSUBPS:
  case XED_ICLASS_VADDSUBPD:
  case XED_ICLASS_VADDSUBPS:
    return writeOperand(0,
                        b.add(readOperand(0),
                              negateAlternating(readOperand(1), /*even=*/true),
                              getRoundingMode()));
  case XED_ICLASS_PFPNACC:
  case XED_ICLASS_PFACC:
  case XED_ICLASS_PHADDW:
  case XED_ICLASS_PHADDD:
  case XED_ICLASS_HADDPS:
  case XED_ICLASS_HADDPD:
  case XED_ICLASS_VPHADDW:
  case XED_ICLASS_VPHADDD:
  case XED_ICLASS_VHADDPS:
  case XED_ICLASS_VHADDPD:
    return liftHorizontal(/*subtract=*/false);
  case XED_ICLASS_PFNACC:
  case XED_ICLASS_PHSUBW:
  case XED_ICLASS_PHSUBD:
  case XED_ICLASS_HSUBPS:
  case XED_ICLASS_HSUBPD:
  case XED_ICLASS_VPHSUBW:
  case XED_ICLASS_VPHSUBD:
  case XED_ICLASS_VHSUBPS:
  case XED_ICLASS_VHSUBPD:
    return liftHorizontal(/*subtract=*/true);
  case XED_ICLASS_PHADDSW:
  case XED_ICLASS_VPHADDSW:
    return liftHorizontal(/*subtract=*/false, /*saturate=*/true);
  case XED_ICLASS_PHSUBSW:
  case XED_ICLASS_VPHSUBSW:
    return liftHorizontal(/*subtract=*/true, /*saturate=*/true);
  case XED_ICLASS_PACKSSWB:
  case XED_ICLASS_VPACKSSWB:
    return liftPack(8, /*isSigned=*/true);
  case XED_ICLASS_PACKUSWB:
  case XED_ICLASS_VPACKUSWB:
    return liftPack(8, /*isSigned=*/false);
  case XED_ICLASS_PACKSSDW:
  case XED_ICLASS_VPACKSSDW:
    return liftPack(16, /*isSigned=*/true);
  case XED_ICLASS_PACKUSDW:
  case XED_ICLASS_VPACKUSDW:
    return liftPack(16, /*isSigned=*/false);
  case XED_ICLASS_PHMINPOSUW:
  case XED_ICLASS_VPHMINPOSUW: {
    Value words = readOperand(0);
    Value min =
        b.create<vector::Reduction>(vector::CombiningKind::MINUI, words);
    // At least one lane matches. Counting trailing zeros breaks ties in
    // favor of the lowest index, which occupies bits 18:16 of the result.
    Value splat = b.create<vector::Broadcast>(operands.vectorType, min);
    Value matches = b.bitcast(b.getI8Type(), b.eq(words, splat));
    Value index = b.cttz(matches);
    Value dst = getStorage(operands.outputs.front());
    return b.store(dst, b.zext(dst.getType(), join(index, min)))
        .getInstruction();
  }
  case XED_ICLASS_PSADBW:
  case XED_ICLASS_VPSADBW:
    return liftSumAbsoluteDifferences(SADKind::Packed);
  case XED_ICLASS_MPSADBW:
  case XED_ICLASS_VMPSADBW:
    return liftSumAbsoluteDifferences(SADKind::Multiple);
  case XED_ICLASS_VDBPSADBW:
    return liftSumAbsoluteDifferences(SADKind::DoubleBlock);
  case XED_ICLASS_PAVGB:
  case XED_ICLASS_PAVGUSB:
  case XED_ICLASS_PAVGW:
  case XED_ICLASS_VPAVGB:
  case XED_ICLASS_VPAVGW: {
    Value lhs = readOperand(0), rhs = readOperand(1);
    // ceil((a + b) / 2) without losing the carry out of each element.
    Value half = b.lshr(b.bitXor(lhs, rhs), b.constant(operands.vectorType, 1));
    return writeOperand(0, b.sub(b.bitOr(lhs, rhs), half));
  }
  case XED_ICLASS_PMULHW:
  case XED_ICLASS_VPMULHW:
    return liftHighMultiply(/*isSigned=*/true);
  case XED_ICLASS_PMULHUW:
  case XED_ICLASS_VPMULHUW:
    return liftHighMultiply(/*isSigned=*/false);
  case XED_ICLASS_PMULHRW:
    return liftHighMultiply(/*isSigned=*/true, /*roundBits=*/16);
  case XED_ICLASS_PMULHRSW:
  case XED_ICLASS_VPMULHRSW:
    return liftHighMultiply(/*isSigned=*/true, /*roundBits=*/15);
  case XED_ICLASS_PMULDQ:
  case XED_ICLASS_VPMULDQ:
    return liftEvenMultiply(/*isSigned=*/true);
  case XED_ICLASS_PMULUDQ:
  case XED_ICLASS_VPMULUDQ:
    return liftEvenMultiply(/*isSigned=*/false);
  case XED_ICLASS_SHA1MSG1:
  case XED_ICLASS_SHA1MSG2:
  case XED_ICLASS_SHA1NEXTE:
    return liftSHA1Schedule();
  case XED_ICLASS_SHA256MSG1:
  case XED_ICLASS_VSHA512MSG1:
    return liftSHA2Schedule(/*first=*/true);
  case XED_ICLASS_SHA256MSG2:
  case XED_ICLASS_VSHA512MSG2:
    return liftSHA2Schedule(/*first=*/false);
  case XED_ICLASS_SHA1RNDS4:
    return liftSHA1Rounds();
  case XED_ICLASS_SHA256RNDS2:
  case XED_ICLASS_VSHA512RNDS2:
    return liftSHA2Rounds();
  case XED_ICLASS_VSM3MSG1:
    return liftSM3Schedule(/*first=*/true);
  case XED_ICLASS_VSM3MSG2:
    return liftSM3Schedule(/*first=*/false);
  case XED_ICLASS_VSM3RNDS2:
    return liftSM3Rounds();
  case XED_ICLASS_VSM4KEY4:
    return liftSM4Rounds(/*keySchedule=*/true);
  case XED_ICLASS_VSM4RNDS4:
    return liftSM4Rounds(/*keySchedule=*/false);
  case XED_ICLASS_VBMACOR16X16X16:
  case XED_ICLASS_VBMACXOR16X16X16:
    return liftBitMatrixProduct();
  case XED_ICLASS_VPMLDSABFLYDQ:
    return liftMLDSAButterfly();
  case XED_ICLASS_LOADIWKEY:
    return liftLoadWrappingKey();
  case XED_ICLASS_ENCODEKEY128:
  case XED_ICLASS_ENCODEKEY256:
    return liftEncodeKey();
  case XED_ICLASS_AESENC128KL:
  case XED_ICLASS_AESENC256KL:
  case XED_ICLASS_AESENCWIDE128KL:
  case XED_ICLASS_AESENCWIDE256KL:
    return liftHandleAES(/*decrypt=*/false);
  case XED_ICLASS_AESDEC128KL:
  case XED_ICLASS_AESDEC256KL:
  case XED_ICLASS_AESDECWIDE128KL:
  case XED_ICLASS_AESDECWIDE256KL:
    return liftHandleAES(/*decrypt=*/true);
  case XED_ICLASS_XSTORE:
  case XED_ICLASS_REP_XSTORE:
    return liftPadLockRandom();
  case XED_ICLASS_REP_MONTMUL:
    return liftMontgomeryMultiply();
  case XED_ICLASS_REP_XSHA1:
    return liftPadLockHash(160);
  case XED_ICLASS_REP_XSHA256:
    return liftPadLockHash(256);
  case XED_ICLASS_REP_XCRYPTECB:
    return liftPadLockCipher(CipherMode::ECB);
  case XED_ICLASS_REP_XCRYPTCBC:
    return liftPadLockCipher(CipherMode::CBC);
  case XED_ICLASS_REP_XCRYPTCFB:
    return liftPadLockCipher(CipherMode::CFB);
  case XED_ICLASS_REP_XCRYPTCTR:
    return liftPadLockCipher(CipherMode::CTR);
  case XED_ICLASS_REP_XCRYPTOFB:
    return liftPadLockCipher(CipherMode::OFB);
  case XED_ICLASS_CRC32:
    return liftCRC32();
  case XED_ICLASS_PCLMULQDQ:
  case XED_ICLASS_VPCLMULQDQ:
    return liftCarrylessMultiply();
  case XED_ICLASS_GF2P8MULB:
  case XED_ICLASS_VGF2P8MULB:
    return liftGFMultiply();
  case XED_ICLASS_GF2P8AFFINEQB:
  case XED_ICLASS_VGF2P8AFFINEQB:
    return liftGFAffine(/*inverse=*/false);
  case XED_ICLASS_GF2P8AFFINEINVQB:
  case XED_ICLASS_VGF2P8AFFINEINVQB:
    return liftGFAffine(/*inverse=*/true);
  case XED_ICLASS_AESKEYGENASSIST:
  case XED_ICLASS_VAESKEYGENASSIST:
    return liftAESKeyGenAssist();
  case XED_ICLASS_AESIMC:
  case XED_ICLASS_VAESIMC:
    return writeOperand(0, mixColumns(readOperand(0), /*inverse=*/true));
  case XED_ICLASS_AESENC:
  case XED_ICLASS_VAESENC:
    return liftAESRound(/*inverse=*/false, /*last=*/false);
  case XED_ICLASS_AESENCLAST:
  case XED_ICLASS_VAESENCLAST:
    return liftAESRound(/*inverse=*/false, /*last=*/true);
  case XED_ICLASS_AESDEC:
  case XED_ICLASS_VAESDEC:
    return liftAESRound(/*inverse=*/true, /*last=*/false);
  case XED_ICLASS_AESDECLAST:
  case XED_ICLASS_VAESDECLAST:
    return liftAESRound(/*inverse=*/true, /*last=*/true);
  case XED_ICLASS_PMULLW:
  case XED_ICLASS_PMULLD:
  case XED_ICLASS_VPMULLW:
  case XED_ICLASS_VPMULLD:
  case XED_ICLASS_VPMULLQ:
    return writeOperand(0, b.mul(readOperand(0), readOperand(1)));
  case XED_ICLASS_PUNPCKHBW:
  case XED_ICLASS_PUNPCKHWD:
  case XED_ICLASS_PUNPCKHDQ:
  case XED_ICLASS_PUNPCKHQDQ:
  case XED_ICLASS_UNPCKHPS:
  case XED_ICLASS_UNPCKHPD:
  case XED_ICLASS_VPUNPCKHBW:
  case XED_ICLASS_VPUNPCKHWD:
  case XED_ICLASS_VPUNPCKHDQ:
  case XED_ICLASS_VPUNPCKHQDQ:
  case XED_ICLASS_VUNPCKHPS:
  case XED_ICLASS_VUNPCKHPD:
    return liftUnpack(/*high=*/true);
  case XED_ICLASS_VUNPACKB:
    return liftUnpackBytes();
  case XED_ICLASS_VPINTERLEAVEHB:
  case XED_ICLASS_VPINTERLEAVEHW:
    return liftUnpack(/*high=*/true, operands.vectorLength);
  case XED_ICLASS_VPINTERLEAVELB:
  case XED_ICLASS_VPINTERLEAVELW:
    return liftUnpack(/*high=*/false, operands.vectorLength);
  case XED_ICLASS_PUNPCKLBW:
  case XED_ICLASS_PUNPCKLWD:
  case XED_ICLASS_PUNPCKLDQ:
  case XED_ICLASS_PUNPCKLQDQ:
  case XED_ICLASS_UNPCKLPS:
  case XED_ICLASS_UNPCKLPD:
  case XED_ICLASS_VPUNPCKLBW:
  case XED_ICLASS_VPUNPCKLWD:
  case XED_ICLASS_VPUNPCKLDQ:
  case XED_ICLASS_VPUNPCKLQDQ:
  case XED_ICLASS_VUNPCKLPS:
  case XED_ICLASS_VUNPCKLPD:
    return liftUnpack(/*high=*/false);
  case XED_ICLASS_VSHUFI32X4:
  case XED_ICLASS_VSHUFF32X4:
  case XED_ICLASS_VSHUFI64X2:
  case XED_ICLASS_VSHUFF64X2:
    return liftBlockShuffle();
  case XED_ICLASS_PSLLDQ:
  case XED_ICLASS_VPSLLDQ:
    return liftByteShift(/*left=*/true);
  case XED_ICLASS_PSRLDQ:
  case XED_ICLASS_VPSRLDQ:
    return liftByteShift(/*left=*/false);
  case XED_ICLASS_PALIGNR:
  case XED_ICLASS_VPALIGNR:
    return liftAlign(/*bytes=*/true);
  case XED_ICLASS_VALIGND:
  case XED_ICLASS_VALIGNQ:
    return liftAlign(/*bytes=*/false);
  case XED_ICLASS_PSWAPD: {
    Value source = readOperand(1);
    return writeOperand(
        0, b.create<vector::Shuffle>(source, b.constant(source.getType(), 0),
                                     ArrayRef<int64_t>{1, 0}));
  }
  case XED_ICLASS_PSHUFW:
  case XED_ICLASS_PSHUFD:
  case XED_ICLASS_VPSHUFD:
  case XED_ICLASS_SHUFPS:
  case XED_ICLASS_VSHUFPS:
    return liftShuffle(4);
  case XED_ICLASS_SHUFPD:
  case XED_ICLASS_VSHUFPD:
    return liftShuffle(2);
  case XED_ICLASS_PSHUFHW:
  case XED_ICLASS_VPSHUFHW:
    return liftShuffle(8, 4);
  case XED_ICLASS_PSHUFLW:
  case XED_ICLASS_VPSHUFLW:
    return liftShuffle(8);
  case XED_ICLASS_PSHUFB:
  case XED_ICLASS_VPSHUFB:
    return liftLaneShuffle(16);
  case XED_ICLASS_VPMULTISHIFTQB:
  case XED_ICLASS_VPSHUFBITQMB: {
    // Both instructions select a bit position in each qword for every
    // control byte. Only MULTISHIFT wraps a byte across the qword boundary.
    bool singleBit = operands.maskDestination;
    unsigned lanes = operands.vectorLength / 8;
    auto bytes = b.getVectorType({lanes}, b.getI8Type());
    auto wide = b.getVectorType({lanes}, b.getI64Type());
    Value input = readQWordPerByte(singleBit ? 0 : 1, bytes);
    Value control = readOperand(singleBit ? 1 : 0, bytes);
    Value count = b.zext(wide, b.bitAnd(control, b.constant(bytes, 63)));
    if (singleBit)
      return writeMask(b.trunc(getMaskType(bytes), b.lshr(input, count)));
    return writeOperand(0, b.trunc(bytes, b.fshr(input, input, count)));
  }
  case XED_ICLASS_VBITREV:
    return writeOperand(0, b.bitReverse(readOperand(0)));
  case XED_ICLASS_VPPERM: {
    VectorType type = operands.vectorType;
    Value control = readOperand(2);
    Value index = b.bitAnd(control, b.constant(type, 31));
    Value byte =
        b.create<vector::Shuffle>(readOperand(0), readOperand(1), index);
    // Bits 7:6 select the byte, its bit reversal, zero or its sign mask.
    // Bit 5 complements the selected value in all four cases.
    auto test = [&](unsigned bit) {
      Value mask = b.constant(type, 1 << bit);
      return b.eq(b.bitAnd(control, mask), mask);
    };
    Value zero = b.constant(type, 0);
    Value sign = b.ashr(byte, b.constant(type, 7));
    Value high = test(6);
    Value data = b.select(high, b.bitReverse(byte), byte);
    Value fill = b.select(high, sign, zero);
    Value value = b.select(b.slt(control, zero), fill, data);
    return writeOperand(0, b.bitXor(value, b.sext(type, test(5))));
  }
  case XED_ICLASS_VPERMIL2PS:
    return liftLaneShuffle(4, /*twoTables=*/true);
  case XED_ICLASS_VPERMIL2PD:
    return liftLaneShuffle(2, /*twoTables=*/true);
  case XED_ICLASS_VPERMILPS:
    if (operands.getControlByte())
      return liftShuffle(4);
    return liftLaneShuffle(4);
  case XED_ICLASS_VPERMILPD:
    if (operands.getControlByte())
      return liftShuffle(2);
    return liftLaneShuffle(2);
  case XED_ICLASS_VPERMQ:
  case XED_ICLASS_VPERMPD:
    if (operands.getControlByte())
      return liftShuffle(4);
    [[fallthrough]];
  case XED_ICLASS_VPERMB:
  case XED_ICLASS_VPERMW:
  case XED_ICLASS_VPERMD:
  case XED_ICLASS_VPERMPS:
  case XED_ICLASS_VPERMI2B:
  case XED_ICLASS_VPERMI2W:
  case XED_ICLASS_VPERMI2D:
  case XED_ICLASS_VPERMI2Q:
  case XED_ICLASS_VPERMI2PS:
  case XED_ICLASS_VPERMI2PD:
    return liftPermute(/*index=*/0);
  case XED_ICLASS_VPERMT2B:
  case XED_ICLASS_VPERMT2W:
  case XED_ICLASS_VPERMT2D:
  case XED_ICLASS_VPERMT2Q:
  case XED_ICLASS_VPERMT2PS:
  case XED_ICLASS_VPERMT2PD:
    return liftPermute(/*index=*/1);
  case XED_ICLASS_CLZERO: {
    unsigned size = inst.arch->getCacheLineSize();
    // CPUID.01H:EBX[15:8] counts quadwords.
    if (!llvm::isPowerOf2_32(size) || size < 8 || !llvm::isUInt<8>(size / 8))
      return b.emitError("invalid X86 cache line size");
    auto type = inst.arch->getLinearAddressType();
    Value address = operands.memory.getAddress(b, type);
    Value base = b.bitAnd(address, b.constant(type, -int64_t(size)));
    auto line = b.getIntegerType(8 * size);
    return b.store(b.deref(line, base), b.constant(line, 0)).getInstruction();
  }
  case XED_ICLASS_CLFLUSH:
  case XED_ICLASS_CLFLUSHOPT:
  case XED_ICLASS_CLWB:
  case XED_ICLASS_CLDEMOTE: {
    auto cache = b.create<Cache>(getCacheLineAddress());
    auto kind = inst.getIClass();
    if (kind == XED_ICLASS_CLDEMOTE)
      cache.setDemoteAttr(b.getUnitAttr());
    else {
      cache.setWritebackAttr(b.getUnitAttr());
      if (kind != XED_ICLASS_CLWB)
        cache.setInvalidateAttr(b.getUnitAttr());
      if (kind != XED_ICLASS_CLFLUSH)
        cache.setRelaxedAttr(b.getUnitAttr());
    }
    return cache.getInstruction();
  }
  case XED_ICLASS_PREFETCHIT0:
    return liftPrefetch(PrefetchKind::Instruction, 3);
  case XED_ICLASS_PREFETCHIT1:
    return liftPrefetch(PrefetchKind::Instruction, 2);
  case XED_ICLASS_PREFETCHNTA:
    return liftPrefetch(PrefetchKind::Read, 0);
  case XED_ICLASS_PREFETCHRST2:
    return liftPrefetch(PrefetchKind::ReadShared, 1);
  case XED_ICLASS_PREFETCHT2:
    return liftPrefetch(PrefetchKind::Read, 1);
  case XED_ICLASS_VGATHERPF1DPS:
  case XED_ICLASS_VGATHERPF1DPD:
  case XED_ICLASS_VGATHERPF1QPS:
  case XED_ICLASS_VGATHERPF1QPD:
  case XED_ICLASS_PREFETCHT1:
    return liftPrefetch(PrefetchKind::Read, 2);
  case XED_ICLASS_VGATHERPF0DPS:
  case XED_ICLASS_VGATHERPF0DPD:
  case XED_ICLASS_VGATHERPF0QPS:
  case XED_ICLASS_VGATHERPF0QPD:
  case XED_ICLASS_PREFETCH_EXCLUSIVE:
  case XED_ICLASS_PREFETCHT0:
    return liftPrefetch(PrefetchKind::Read, 3);
  case XED_ICLASS_VSCATTERPF0DPS:
  case XED_ICLASS_VSCATTERPF0DPD:
  case XED_ICLASS_VSCATTERPF0QPS:
  case XED_ICLASS_VSCATTERPF0QPD:
  case XED_ICLASS_PREFETCHW:
    return liftPrefetch(PrefetchKind::Write, 3);
  case XED_ICLASS_VSCATTERPF1DPS:
  case XED_ICLASS_VSCATTERPF1DPD:
  case XED_ICLASS_VSCATTERPF1QPS:
  case XED_ICLASS_VSCATTERPF1QPD:
  case XED_ICLASS_PREFETCHWT1:
    return liftPrefetch(PrefetchKind::Write, 2);
  case XED_ICLASS_VGATHERDPD:
  case XED_ICLASS_VGATHERDPS:
  case XED_ICLASS_VGATHERQPD:
  case XED_ICLASS_VGATHERQPS:
  case XED_ICLASS_VPGATHERDD:
  case XED_ICLASS_VPGATHERDQ:
  case XED_ICLASS_VPGATHERQD:
  case XED_ICLASS_VPGATHERQQ:
    return liftIndexedMemory(/*gather=*/true);
  case XED_ICLASS_VSCATTERDPD:
  case XED_ICLASS_VSCATTERDPS:
  case XED_ICLASS_VSCATTERQPD:
  case XED_ICLASS_VSCATTERQPS:
  case XED_ICLASS_VPSCATTERDD:
  case XED_ICLASS_VPSCATTERDQ:
  case XED_ICLASS_VPSCATTERQD:
  case XED_ICLASS_VPSCATTERQQ:
    return liftIndexedMemory(/*gather=*/false);
  case XED_ICLASS_VCOMPRESSPS:
  case XED_ICLASS_VCOMPRESSPD:
  case XED_ICLASS_VPCOMPRESSB:
  case XED_ICLASS_VPCOMPRESSW:
  case XED_ICLASS_VPCOMPRESSD:
  case XED_ICLASS_VPCOMPRESSQ:
    return liftCompact(/*expand=*/false);
  case XED_ICLASS_VEXPANDPS:
  case XED_ICLASS_VEXPANDPD:
  case XED_ICLASS_VPEXPANDB:
  case XED_ICLASS_VPEXPANDW:
  case XED_ICLASS_VPEXPANDD:
  case XED_ICLASS_VPEXPANDQ:
    return liftCompact(/*expand=*/true);
  case XED_ICLASS_VBLENDMPS:
  case XED_ICLASS_VBLENDMPD:
  case XED_ICLASS_VPBLENDMB:
  case XED_ICLASS_VPBLENDMW:
  case XED_ICLASS_VPBLENDMD:
  case XED_ICLASS_VPBLENDMQ:
    return writeOperand(0, readOperand(1));
  case XED_ICLASS_VPTERNLOGD:
  case XED_ICLASS_VPTERNLOGQ:
    return liftTernaryLogic();
  case XED_ICLASS_VPCMOV:
    return writeOperand(
        0, b.select(readOperand(2), readOperand(0), readOperand(1)));
  case XED_ICLASS_BLENDVPD:
  case XED_ICLASS_BLENDVPS:
  case XED_ICLASS_PBLENDVB:
  case XED_ICLASS_VBLENDVPD:
  case XED_ICLASS_VBLENDVPS:
  case XED_ICLASS_VPBLENDVB: {
    Value control = operands.inputs.size() == 3
                        ? readOperand(2)
                        : readVector(inst.arch->xmm0, operands.vectorType);
    Value active = b.slt(control, b.constant(operands.vectorType, 0));
    return writeOperand(0, b.select(active, readOperand(1), readOperand(0)));
  }
  case XED_ICLASS_BLENDPS:
  case XED_ICLASS_BLENDPD:
  case XED_ICLASS_PBLENDW:
  case XED_ICLASS_VBLENDPS:
  case XED_ICLASS_VBLENDPD:
  case XED_ICLASS_VPBLENDD:
  case XED_ICLASS_VPBLENDW:
    return liftBlend();
  case XED_ICLASS_VPERM2I128:
  case XED_ICLASS_VPERM2F128:
    return liftPermuteHalves();
  case XED_ICLASS_VBROADCASTF32X2:
  case XED_ICLASS_VBROADCASTI32X2:
    return liftGroupBroadcast(32, 2);
  case XED_ICLASS_VBROADCASTF128:
  case XED_ICLASS_VBROADCASTI128:
  case XED_ICLASS_VBROADCASTF32X4:
  case XED_ICLASS_VBROADCASTI32X4:
    return liftGroupBroadcast(32, 4);
  case XED_ICLASS_VBROADCASTF32X8:
  case XED_ICLASS_VBROADCASTI32X8:
    return liftGroupBroadcast(32, 8);
  case XED_ICLASS_VBROADCASTF64X2:
  case XED_ICLASS_VBROADCASTI64X2:
    return liftGroupBroadcast(64, 2);
  case XED_ICLASS_VBROADCASTF64X4:
  case XED_ICLASS_VBROADCASTI64X4:
    return liftGroupBroadcast(64, 4);
  case XED_ICLASS_VBROADCASTSS:
  case XED_ICLASS_VBROADCASTSD:
  case XED_ICLASS_VPBROADCASTB:
  case XED_ICLASS_VPBROADCASTW:
  case XED_ICLASS_VPBROADCASTD:
  case XED_ICLASS_VPBROADCASTQ:
    return liftBroadcast();
  case XED_ICLASS_VPBROADCASTMB2Q:
    return liftBroadcast(8);
  case XED_ICLASS_VPBROADCASTMW2D:
    return liftBroadcast(16);
  case XED_ICLASS_PMOVSXBW:
  case XED_ICLASS_PMOVSXBD:
  case XED_ICLASS_PMOVSXBQ:
  case XED_ICLASS_VPMOVSXBW:
  case XED_ICLASS_VPMOVSXBD:
  case XED_ICLASS_VPMOVSXBQ:
    return liftExtension(/*isSigned=*/true, 8);
  case XED_ICLASS_PMOVSXWD:
  case XED_ICLASS_PMOVSXWQ:
  case XED_ICLASS_VPMOVSXWD:
  case XED_ICLASS_VPMOVSXWQ:
    return liftExtension(/*isSigned=*/true, 16);
  case XED_ICLASS_PMOVSXDQ:
  case XED_ICLASS_VPMOVSXDQ:
    return liftExtension(/*isSigned=*/true, 32);
  case XED_ICLASS_PMOVZXBW:
  case XED_ICLASS_PMOVZXBD:
  case XED_ICLASS_PMOVZXBQ:
  case XED_ICLASS_VPMOVZXBW:
  case XED_ICLASS_VPMOVZXBD:
  case XED_ICLASS_VPMOVZXBQ:
    return liftExtension(/*isSigned=*/false, 8);
  case XED_ICLASS_PMOVZXWD:
  case XED_ICLASS_PMOVZXWQ:
  case XED_ICLASS_VPMOVZXWD:
  case XED_ICLASS_VPMOVZXWQ:
    return liftExtension(/*isSigned=*/false, 16);
  case XED_ICLASS_PMOVZXDQ:
  case XED_ICLASS_VPMOVZXDQ:
    return liftExtension(/*isSigned=*/false, 32);
  case XED_ICLASS_POPF:
  case XED_ICLASS_POPFD:
  case XED_ICLASS_POPFQ:
    return liftPopFlags();
  case XED_ICLASS_PUSHF:
  case XED_ICLASS_PUSHFD:
  case XED_ICLASS_PUSHFQ:
  case XED_ICLASS_PUSH:
  case XED_ICLASS_PUSHP:
  case XED_ICLASS_PUSH2:
  case XED_ICLASS_PUSH2P:
  case XED_ICLASS_PUSHA:
  case XED_ICLASS_PUSHAD:
  case XED_ICLASS_POPA:
  case XED_ICLASS_POPAD:
  case XED_ICLASS_POP2:
  case XED_ICLASS_POP2P:
    return liftStackTransfer();
  case XED_ICLASS_POP:
  case XED_ICLASS_POPP:
    return liftPop(/*leave=*/false);
  case XED_ICLASS_ENTER:
    return liftEnter();
  case XED_ICLASS_LEAVE:
    return liftPop(/*leave=*/true);
  case XED_ICLASS_LEA: {
    auto type = cast<IntegerType>(getStorage(operands.outputs[0]).getType());
    return writeOperand(0, operands.memory.getAddress(b, type));
  }
  case XED_ICLASS_MOVSX:
  case XED_ICLASS_MOVSXD:
  case XED_ICLASS_MOVZX: {
    Value value = readOperand(0);
    Type dest = getStorage(operands.outputs[0]).getType();
    if (dest == value.getType())
      return writeOperand(0, value);
    if (inst.getIClass() == XED_ICLASS_MOVZX)
      return writeOperand(0, b.zext(dest, value));
    return writeOperand(0, b.sext(dest, value));
  }
  case XED_ICLASS_PMOVMSKB:
  case XED_ICLASS_VPMOVMSKB:
  case XED_ICLASS_MOVMSKPD:
  case XED_ICLASS_MOVMSKPS:
  case XED_ICLASS_VMOVMSKPD:
  case XED_ICLASS_VMOVMSKPS:
  case XED_ICLASS_VPMOVB2M:
  case XED_ICLASS_VPMOVW2M:
  case XED_ICLASS_VPMOVD2M:
  case XED_ICLASS_VPMOVQ2M:
    return writeMask(b.slt(readOperand(0), b.constant(operands.vectorType, 0)));
  case XED_ICLASS_VPMOVM2B:
  case XED_ICLASS_VPMOVM2W:
  case XED_ICLASS_VPMOVM2D:
  case XED_ICLASS_VPMOVM2Q: {
    auto type = operands.vectorType;
    Value bits = readOperand(0, cast<VectorType>(getMaskType(type)));
    return writeOperand(0, b.sext(type, bits));
  }
  case XED_ICLASS_VPMOVWB:
    return liftNarrow(16, 8, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVDB:
    return liftNarrow(32, 8, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVDW:
    return liftNarrow(32, 16, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVQB:
    return liftNarrow(64, 8, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVQW:
    return liftNarrow(64, 16, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVQD:
    return liftNarrow(64, 32, NarrowKind::Truncate);
  case XED_ICLASS_VPMOVSWB:
    return liftNarrow(16, 8, NarrowKind::Signed);
  case XED_ICLASS_VPMOVSDB:
    return liftNarrow(32, 8, NarrowKind::Signed);
  case XED_ICLASS_VPMOVSDW:
    return liftNarrow(32, 16, NarrowKind::Signed);
  case XED_ICLASS_VPMOVSQB:
    return liftNarrow(64, 8, NarrowKind::Signed);
  case XED_ICLASS_VPMOVSQW:
    return liftNarrow(64, 16, NarrowKind::Signed);
  case XED_ICLASS_VPMOVSQD:
    return liftNarrow(64, 32, NarrowKind::Signed);
  case XED_ICLASS_VPMOVUSWB:
    return liftNarrow(16, 8, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVUSDB:
    return liftNarrow(32, 8, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVUSDW:
    return liftNarrow(32, 16, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVUSQB:
    return liftNarrow(64, 8, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVUSQW:
    return liftNarrow(64, 16, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVUSQD:
    return liftNarrow(64, 32, NarrowKind::Unsigned);
  case XED_ICLASS_VPMOVSSDB:
    return liftNarrow(32, 8, NarrowKind::Symmetric);
  case XED_ICLASS_VMASKMOVPS:
  case XED_ICLASS_VMASKMOVPD:
  case XED_ICLASS_VPMASKMOVD:
  case XED_ICLASS_VPMASKMOVQ:
    return liftMaskMove(0);
  case XED_ICLASS_MASKMOVQ:
  case XED_ICLASS_MASKMOVDQU:
  case XED_ICLASS_VMASKMOVDQU:
    return liftMaskMove(1);
  case XED_ICLASS_VMOVW:
    return liftLowMove(16);
  case XED_ICLASS_MOVD:
  case XED_ICLASS_VMOVD:
    return liftLowMove(32);
  case XED_ICLASS_MOVQ:
  case XED_ICLASS_VMOVQ:
  case XED_ICLASS_MOVDQ2Q:
  case XED_ICLASS_MOVQ2DQ:
    return liftLowMove(64);
  case XED_ICLASS_LDMXCSR:
  case XED_ICLASS_VLDMXCSR:
    return b.store(inst.arch->mxcsr, readOperand(0)).getInstruction();
  case XED_ICLASS_STMXCSR:
  case XED_ICLASS_VSTMXCSR:
    return writeOperand(0, b.load(inst.arch->mxcsr));
  case XED_ICLASS_PEXTRB:
  case XED_ICLASS_VPEXTRB:
    return liftExtract(8);
  case XED_ICLASS_PEXTRW:
  case XED_ICLASS_VPEXTRW:
  case XED_ICLASS_PEXTRW_SSE4:
  case XED_ICLASS_VPEXTRW_C5:
    return liftExtract(16);
  case XED_ICLASS_PEXTRD:
  case XED_ICLASS_VPEXTRD:
  case XED_ICLASS_EXTRACTPS:
  case XED_ICLASS_VEXTRACTPS:
    return liftExtract(32);
  case XED_ICLASS_EXTRQ:
    return liftQuadwordField(/*insert=*/false);
  case XED_ICLASS_INSERTQ:
    return liftQuadwordField(/*insert=*/true);
  case XED_ICLASS_PEXTRQ:
  case XED_ICLASS_VPEXTRQ:
    return liftExtract(64);
  case XED_ICLASS_VEXTRACTF128:
  case XED_ICLASS_VEXTRACTI128:
  case XED_ICLASS_VEXTRACTF32X4:
  case XED_ICLASS_VEXTRACTI32X4:
    return liftExtract(32, 4);
  case XED_ICLASS_VEXTRACTF32X8:
  case XED_ICLASS_VEXTRACTI32X8:
    return liftExtract(32, 8);
  case XED_ICLASS_VEXTRACTF64X2:
  case XED_ICLASS_VEXTRACTI64X2:
    return liftExtract(64, 2);
  case XED_ICLASS_VEXTRACTF64X4:
  case XED_ICLASS_VEXTRACTI64X4:
    return liftExtract(64, 4);
  case XED_ICLASS_PINSRB:
  case XED_ICLASS_VPINSRB:
    return liftInsert(8);
  case XED_ICLASS_PINSRW:
  case XED_ICLASS_VPINSRW:
    return liftInsert(16);
  case XED_ICLASS_PINSRD:
  case XED_ICLASS_VPINSRD:
    return liftInsert(32);
  case XED_ICLASS_PINSRQ:
  case XED_ICLASS_VPINSRQ:
    return liftInsert(64);
  case XED_ICLASS_VINSERTF128:
  case XED_ICLASS_VINSERTI128:
  case XED_ICLASS_VINSERTF32X4:
  case XED_ICLASS_VINSERTI32X4:
    return liftInsert(32, 4);
  case XED_ICLASS_VINSERTF32X8:
  case XED_ICLASS_VINSERTI32X8:
    return liftInsert(32, 8);
  case XED_ICLASS_VINSERTF64X2:
  case XED_ICLASS_VINSERTI64X2:
    return liftInsert(64, 2);
  case XED_ICLASS_VINSERTF64X4:
  case XED_ICLASS_VINSERTI64X4:
    return liftInsert(64, 4);
  case XED_ICLASS_INSERTPS:
  case XED_ICLASS_VINSERTPS:
    return liftInsertPS();
  case XED_ICLASS_MOVDDUP:
  case XED_ICLASS_VMOVDDUP:
  case XED_ICLASS_MOVSLDUP:
  case XED_ICLASS_VMOVSLDUP:
    return liftDuplicate(0);
  case XED_ICLASS_MOVSHDUP:
  case XED_ICLASS_VMOVSHDUP:
    return liftDuplicate(1);
  case XED_ICLASS_MOVHLPS:
  case XED_ICLASS_VMOVHLPS:
  case XED_ICLASS_MOVLPD:
  case XED_ICLASS_MOVLPS:
  case XED_ICLASS_VMOVLPD:
  case XED_ICLASS_VMOVLPS:
    return liftHalfMove(/*high=*/false);
  case XED_ICLASS_MOVLHPS:
  case XED_ICLASS_VMOVLHPS:
  case XED_ICLASS_MOVHPD:
  case XED_ICLASS_MOVHPS:
  case XED_ICLASS_VMOVHPD:
  case XED_ICLASS_VMOVHPS:
    return liftHalfMove(/*high=*/true);
  case XED_ICLASS_MOVSS:
  case XED_ICLASS_MOVSD_XMM:
    if (!operands.memory.elementType)
      operands.upperSource = cast<Value>(operands.outputs.front());
    return writeOperand(0, readOperand(0));
  case XED_ICLASS_VMOVSH:
  case XED_ICLASS_VMOVSS:
  case XED_ICLASS_VMOVSD:
    return writeOperand(0, readOperand(operands.inputs.size() - 1));
  case XED_ICLASS_MOVDIR64B: {
    // The first operand addresses the implicit ES destination. Only the
    // second operand supplies data.
    auto *store = writeOperand(0, readOperand(1));
    store->setAttr("x86.cache", b.getAttr<x86::DirectStoreAttr>());
    return store;
  }
  case XED_ICLASS_MOVDIRI:
    return liftMove(b.getAttr<x86::DirectStoreAttr>());
  case XED_ICLASS_MOVRS:
  case XED_ICLASS_VMOVRSB:
  case XED_ICLASS_VMOVRSW:
  case XED_ICLASS_VMOVRSD:
  case XED_ICLASS_VMOVRSQ:
    return liftMove(b.getAttr<x86::ReadSharedAttr>());
  case XED_ICLASS_MOVNTSD:
  case XED_ICLASS_MOVNTSS: {
    Instruction *store =
        liftLowMove(inst.getIClass() == XED_ICLASS_MOVNTSD ? 64 : 32);
    store->setAttr("x86.cache", b.getAttr<x86::NonTemporalAttr>());
    return store;
  }
  case XED_ICLASS_MOVNTDQA:
  case XED_ICLASS_MOVNTDQ:
  case XED_ICLASS_MOVNTI:
  case XED_ICLASS_MOVNTPD:
  case XED_ICLASS_MOVNTPS:
  case XED_ICLASS_MOVNTQ:
  case XED_ICLASS_VMOVNTDQA:
  case XED_ICLASS_VMOVNTDQ:
  case XED_ICLASS_VMOVNTPD:
  case XED_ICLASS_VMOVNTPS:
    return liftMove(b.getAttr<x86::NonTemporalAttr>());
  case XED_ICLASS_CMPXCHG:
  case XED_ICLASS_CMPXCHG_LOCK:
    return liftCompareExchange(/*pair=*/false);
  case XED_ICLASS_CMPXCHG8B:
  case XED_ICLASS_CMPXCHG8B_LOCK:
  case XED_ICLASS_CMPXCHG16B:
  case XED_ICLASS_CMPXCHG16B_LOCK:
    return liftCompareExchange(/*pair=*/true);
  case XED_ICLASS_XADD:
  case XED_ICLASS_XADD_LOCK: {
    Value dst = getStorage(operands.outputs[0]);
    Value src = getStorage(operands.outputs[1]);
    Value old = readOperand(0);
    Value sum = b.add(old, readOperand(1), flags);
    // Both inputs, including any base register of dst, must be read
    // before replacing src. The sum wins if both registers coincide.
    auto update = b.parallelStore({src, dst}, {old, sum});
    if (operands.ordering)
      update->setAttr("x86.ordering", operands.ordering);
    return update.getInstruction();
  }
  case XED_ICLASS_XCHG: {
    auto exchange = b.exchange(getStorage(operands.outputs[0]),
                               getStorage(operands.outputs[1]));
    if (operands.ordering)
      exchange->setAttr("x86.ordering", operands.ordering);
    return exchange.getInstruction();
  }
  case XED_ICLASS_RDFSBASE:
  case XED_ICLASS_RDGSBASE:
  case XED_ICLASS_WRFSBASE:
  case XED_ICLASS_WRGSBASE: {
    Value value = readOperand(0);
    auto dest =
        cast<IntegerType>(getStorage(operands.outputs.front()).getType());
    unsigned width = cast<IntegerType>(value.getType()).getWidth();
    if (width > dest.getWidth())
      value = b.trunc(dest, value);
    else if (width < dest.getWidth())
      value = b.zext(dest, value);
    return writeOperand(0, value);
  }
  case XED_ICLASS_KMOVB:
  case XED_ICLASS_KMOVW:
  case XED_ICLASS_KMOVD:
  case XED_ICLASS_KMOVQ:
  case XED_ICLASS_MOV_CR:
  case XED_ICLASS_MOV_DR:
  case XED_ICLASS_MOV:
  case XED_ICLASS_XLAT:
  case XED_ICLASS_LDDQU:
  case XED_ICLASS_VLDDQU:
  case XED_ICLASS_MOVAPD:
  case XED_ICLASS_MOVAPS:
  case XED_ICLASS_MOVDQA:
  case XED_ICLASS_MOVDQU:
  case XED_ICLASS_MOVUPD:
  case XED_ICLASS_MOVUPS:
  case XED_ICLASS_VMOVAPD:
  case XED_ICLASS_VMOVAPS:
  case XED_ICLASS_VMOVDQA:
  case XED_ICLASS_VMOVDQA32:
  case XED_ICLASS_VMOVDQA64:
  case XED_ICLASS_VMOVDQU:
  case XED_ICLASS_VMOVDQU8:
  case XED_ICLASS_VMOVDQU16:
  case XED_ICLASS_VMOVDQU32:
  case XED_ICLASS_VMOVDQU64:
  case XED_ICLASS_VMOVUPD:
  case XED_ICLASS_VMOVUPS:
    return liftMove();
  case XED_ICLASS_CMPOXADD:
    return liftCompareAdd(b.getAttr<x86::OverflowAttr>());
  case XED_ICLASS_CMPNOXADD:
    return liftCompareAdd(b.getAttr<x86::NoOverflowAttr>());
  case XED_ICLASS_CMPBXADD:
    return liftCompareAdd(b.getAttr<x86::BelowAttr>());
  case XED_ICLASS_CMPNBXADD:
    return liftCompareAdd(b.getAttr<x86::AboveEqualAttr>());
  case XED_ICLASS_CMPZXADD:
    return liftCompareAdd(b.getAttr<x86::EqualAttr>());
  case XED_ICLASS_CMPNZXADD:
    return liftCompareAdd(b.getAttr<x86::NotEqualAttr>());
  case XED_ICLASS_CMPBEXADD:
    return liftCompareAdd(b.getAttr<x86::BelowEqualAttr>());
  case XED_ICLASS_CMPNBEXADD:
    return liftCompareAdd(b.getAttr<x86::AboveAttr>());
  case XED_ICLASS_CMPSXADD:
    return liftCompareAdd(b.getAttr<x86::SignAttr>());
  case XED_ICLASS_CMPNSXADD:
    return liftCompareAdd(b.getAttr<x86::NoSignAttr>());
  case XED_ICLASS_CMPPXADD:
    return liftCompareAdd(b.getAttr<x86::ParityAttr>());
  case XED_ICLASS_CMPNPXADD:
    return liftCompareAdd(b.getAttr<x86::NoParityAttr>());
  case XED_ICLASS_CMPLXADD:
    return liftCompareAdd(b.getAttr<x86::LessAttr>());
  case XED_ICLASS_CMPNLXADD:
    return liftCompareAdd(b.getAttr<x86::GreaterEqualAttr>());
  case XED_ICLASS_CMPLEXADD:
    return liftCompareAdd(b.getAttr<x86::LessEqualAttr>());
  case XED_ICLASS_CMPNLEXADD:
    return liftCompareAdd(b.getAttr<x86::GreaterAttr>());
  case XED_ICLASS_CFCMOVO:
    return liftConditionalFaultingMove(b.getAttr<x86::OverflowAttr>());
  case XED_ICLASS_CFCMOVNO:
    return liftConditionalFaultingMove(b.getAttr<x86::NoOverflowAttr>());
  case XED_ICLASS_CFCMOVB:
    return liftConditionalFaultingMove(b.getAttr<x86::BelowAttr>());
  case XED_ICLASS_CFCMOVNB:
    return liftConditionalFaultingMove(b.getAttr<x86::AboveEqualAttr>());
  case XED_ICLASS_CFCMOVZ:
    return liftConditionalFaultingMove(b.getAttr<x86::EqualAttr>());
  case XED_ICLASS_CFCMOVNZ:
    return liftConditionalFaultingMove(b.getAttr<x86::NotEqualAttr>());
  case XED_ICLASS_CFCMOVBE:
    return liftConditionalFaultingMove(b.getAttr<x86::BelowEqualAttr>());
  case XED_ICLASS_CFCMOVNBE:
    return liftConditionalFaultingMove(b.getAttr<x86::AboveAttr>());
  case XED_ICLASS_CFCMOVS:
    return liftConditionalFaultingMove(b.getAttr<x86::SignAttr>());
  case XED_ICLASS_CFCMOVNS:
    return liftConditionalFaultingMove(b.getAttr<x86::NoSignAttr>());
  case XED_ICLASS_CFCMOVP:
    return liftConditionalFaultingMove(b.getAttr<x86::ParityAttr>());
  case XED_ICLASS_CFCMOVNP:
    return liftConditionalFaultingMove(b.getAttr<x86::NoParityAttr>());
  case XED_ICLASS_CFCMOVL:
    return liftConditionalFaultingMove(b.getAttr<x86::LessAttr>());
  case XED_ICLASS_CFCMOVNL:
    return liftConditionalFaultingMove(b.getAttr<x86::GreaterEqualAttr>());
  case XED_ICLASS_CFCMOVLE:
    return liftConditionalFaultingMove(b.getAttr<x86::LessEqualAttr>());
  case XED_ICLASS_CFCMOVNLE:
    return liftConditionalFaultingMove(b.getAttr<x86::GreaterAttr>());
  case XED_ICLASS_JO:
  case XED_ICLASS_SETO:
  case XED_ICLASS_CMOVO:
    return liftConditional(b.getAttr<x86::OverflowAttr>());
  case XED_ICLASS_JNO:
  case XED_ICLASS_SETNO:
  case XED_ICLASS_CMOVNO:
    return liftConditional(b.getAttr<x86::NoOverflowAttr>());
  case XED_ICLASS_JB:
  case XED_ICLASS_SETB:
  case XED_ICLASS_CMOVB:
    return liftConditional(b.getAttr<x86::BelowAttr>());
  case XED_ICLASS_JNB:
  case XED_ICLASS_SETNB:
  case XED_ICLASS_CMOVNB:
    return liftConditional(b.getAttr<x86::AboveEqualAttr>());
  case XED_ICLASS_JZ:
  case XED_ICLASS_SETZ:
  case XED_ICLASS_CMOVZ:
    return liftConditional(b.getAttr<x86::EqualAttr>());
  case XED_ICLASS_JNZ:
  case XED_ICLASS_SETNZ:
  case XED_ICLASS_CMOVNZ:
    return liftConditional(b.getAttr<x86::NotEqualAttr>());
  case XED_ICLASS_JBE:
  case XED_ICLASS_SETBE:
  case XED_ICLASS_CMOVBE:
    return liftConditional(b.getAttr<x86::BelowEqualAttr>());
  case XED_ICLASS_JNBE:
  case XED_ICLASS_SETNBE:
  case XED_ICLASS_CMOVNBE:
    return liftConditional(b.getAttr<x86::AboveAttr>());
  case XED_ICLASS_JS:
  case XED_ICLASS_SETS:
  case XED_ICLASS_CMOVS:
    return liftConditional(b.getAttr<x86::SignAttr>());
  case XED_ICLASS_JNS:
  case XED_ICLASS_SETNS:
  case XED_ICLASS_CMOVNS:
    return liftConditional(b.getAttr<x86::NoSignAttr>());
  case XED_ICLASS_JP:
  case XED_ICLASS_SETP:
  case XED_ICLASS_CMOVP:
    return liftConditional(b.getAttr<x86::ParityAttr>());
  case XED_ICLASS_JNP:
  case XED_ICLASS_SETNP:
  case XED_ICLASS_CMOVNP:
    return liftConditional(b.getAttr<x86::NoParityAttr>());
  case XED_ICLASS_JL:
  case XED_ICLASS_SETL:
  case XED_ICLASS_CMOVL:
    return liftConditional(b.getAttr<x86::LessAttr>());
  case XED_ICLASS_JNL:
  case XED_ICLASS_SETNL:
  case XED_ICLASS_CMOVNL:
    return liftConditional(b.getAttr<x86::GreaterEqualAttr>());
  case XED_ICLASS_JLE:
  case XED_ICLASS_SETLE:
  case XED_ICLASS_CMOVLE:
    return liftConditional(b.getAttr<x86::LessEqualAttr>());
  case XED_ICLASS_JNLE:
  case XED_ICLASS_SETNLE:
  case XED_ICLASS_CMOVNLE:
    return liftConditional(b.getAttr<x86::GreaterAttr>());
  case XED_ICLASS_LOOP:
    return liftLoop();
  case XED_ICLASS_LOOPE:
    return liftLoop(b.getAttr<x86::EqualAttr>());
  case XED_ICLASS_LOOPNE:
    return liftLoop(b.getAttr<x86::NotEqualAttr>());
  case XED_ICLASS_JCXZ:
  case XED_ICLASS_JECXZ:
  case XED_ICLASS_JRCXZ: {
    Value count = b.load(operands.counter);
    return liftBranch(b.eq(count, b.constant(count.getType(), 0)));
  }
  case XED_ICLASS_INT:
    return b.trap(readOperand(0)).getInstruction();
  case XED_ICLASS_INTO: {
    auto overflow = stream.getCondition(b, b.getAttr<x86::OverflowAttr>());
    if (failed(overflow))
      return b.emitError("missing overflow flag for INTO");
    return trapIf(*overflow, 4);
  }
  case XED_ICLASS_BOUND: {
    // Both endpoints are signed and inclusive. One load supplies the
    // adjacent lower and upper bounds in little-endian order.
    Value index = readOperand(0), bounds = readOperand(1);
    auto type = cast<IntegerType>(index.getType());
    Value shift = b.constant(bounds.getType(), type.getWidth());
    Value lower = b.trunc(type, bounds);
    Value upper = b.trunc(type, b.lshr(bounds, shift));
    return trapIf(b.bitOr(b.slt(index, lower), b.slt(upper, index)), 5);
  }
  case XED_ICLASS_SYSCALL:
  case XED_ICLASS_SYSCALL_AMD:
  case XED_ICLASS_SYSENTER:
    return liftSystemCall();
  case XED_ICLASS_SYSRET:
  case XED_ICLASS_SYSRET64:
  case XED_ICLASS_SYSRET_AMD:
  case XED_ICLASS_SYSEXIT:
  case XED_ICLASS_RET_FAR:
  case XED_ICLASS_IRET:
  case XED_ICLASS_IRETD:
  case XED_ICLASS_IRETQ:
  case XED_ICLASS_ERETS:
  case XED_ICLASS_ERETU:
  case XED_ICLASS_RSM:
  case XED_ICLASS_UIRET:
    return liftReturn();
  case XED_ICLASS_CALL_FAR:
  case XED_ICLASS_JMP_FAR:
    return liftFarTransfer();
  case XED_ICLASS_CALL_NEAR:
    return b.call(readOperand(0)).getInstruction();
  case XED_ICLASS_JMPABS:
  case XED_ICLASS_JMP:
    return b.jump(readOperand(0)).getInstruction();
  case XED_ICLASS_RDMSR:
    return liftMSR(/*write=*/false, /*user=*/false);
  case XED_ICLASS_WRMSR:
  case XED_ICLASS_WRMSRNS:
    return liftMSR(/*write=*/true, /*user=*/false);
  case XED_ICLASS_URDMSR:
    return liftMSR(/*write=*/false, /*user=*/true);
  case XED_ICLASS_UWRMSR:
    return liftMSR(/*write=*/true, /*user=*/true);
  case XED_ICLASS_LKGS:
    return liftSegmentTransfer();
  case XED_ICLASS_CLTS:
  case XED_ICLASS_LMSW:
  case XED_ICLASS_SMSW:
    return liftMachineStatus();
  case XED_ICLASS_SWAPGS: {
    // IA32_KERNEL_GS_BASE holds the inactive base across the exchange.
    Value index = b.constant(b.getI32Type(), 0xc0000102);
    Value base = b.create<x86::MSR>(RefType::get(b.getI64Type()), index);
    return b.exchange(inst.arch->gsbase, base).getInstruction();
  }
  case XED_ICLASS_SGDT:
  case XED_ICLASS_SIDT:
  case XED_ICLASS_LGDT:
  case XED_ICLASS_LIDT:
  case XED_ICLASS_SLDT:
  case XED_ICLASS_STR: {
    Value value = readOperand(0);
    Type dest = getElementTypeOrSelf(getStorage(operands.outputs[0]).getType());
    if (operands.shortDescriptorBase)
      value = b.bitAnd(value, b.constant(dest, 0xffffffffff));
    if (value.getType() != dest)
      value = b.zext(dest, value);
    return writeOperand(0, value);
  }
  case XED_ICLASS_XGETBV:
  case XED_ICLASS_XSETBV:
    return liftExtendedControl(inst.getIClass() == XED_ICLASS_XSETBV);
  case XED_ICLASS_RDPKRU:
  case XED_ICLASS_WRPKRU:
    return liftProtectionKeys(inst.getIClass() == XED_ICLASS_WRPKRU);
  case XED_ICLASS_RDRAND:
  case XED_ICLASS_RDSEED: {
    auto type = cast<IntegerType>(getStorage(operands.outputs[0]).getType());
    if (inst.getIClass() == XED_ICLASS_RDRAND)
      return writeOperand(0,
                          b.create<x86::RDRAND>(type, b.getI1Type()).getWord());
    return writeOperand(0,
                        b.create<x86::RDSEED>(type, b.getI1Type()).getWord());
  }
  case XED_ICLASS_LFENCE:
  case XED_ICLASS_SFENCE:
  case XED_ICLASS_MFENCE:
  case XED_ICLASS_SERIALIZE: {
    auto barrier = b.create<Barrier>();
    auto kind = inst.getIClass();
    if (kind != XED_ICLASS_SFENCE)
      barrier.setLoadsAttr(b.getUnitAttr());
    if (kind != XED_ICLASS_LFENCE)
      barrier.setStoresAttr(b.getUnitAttr());
    if (kind == XED_ICLASS_LFENCE || kind == XED_ICLASS_SERIALIZE)
      barrier.setExecutionAttr(b.getUnitAttr());
    if (kind == XED_ICLASS_SERIALIZE)
      barrier.setFetchAttr(b.getUnitAttr());
    return barrier.getInstruction();
  }
  case XED_ICLASS_IBHF:
    return b.create<x86::IBHF>().getInstruction();
  case XED_ICLASS_MCOMMIT: {
    auto barrier = b.create<Barrier>();
    barrier.setPersistenceAttr(b.getUnitAttr());
    return barrier.getInstruction();
  }
  case XED_ICLASS_PAUSE:
    return b.create<Nop>(b.getUnitAttr()).getInstruction();
  case XED_ICLASS_INVD:
  case XED_ICLASS_WBINVD:
  case XED_ICLASS_WBNOINVD: {
    auto cache = b.create<Cache>();
    if (inst.getIClass() != XED_ICLASS_INVD)
      cache.setWritebackAttr(b.getUnitAttr());
    if (inst.getIClass() != XED_ICLASS_WBNOINVD)
      cache.setInvalidateAttr(b.getUnitAttr());
    return cache.getInstruction();
  }
  case XED_ICLASS_CLI:
  case XED_ICLASS_STI:
    return liftInterruptFlag(inst.getIClass() == XED_ICLASS_STI);
  case XED_ICLASS_CLGI:
  case XED_ICLASS_STGI:
    return b
        .store(inst.arch->gif,
               b.constant(b.getI1Type(), inst.getIClass() == XED_ICLASS_STGI))
        .getInstruction();
  case XED_ICLASS_CLUI:
  case XED_ICLASS_STUI:
    return b
        .store(inst.arch->uif,
               b.constant(b.getI1Type(), inst.getIClass() == XED_ICLASS_STUI))
        .getInstruction();
  case XED_ICLASS_TESTUI:
    return writeCarry(b.load(inst.arch->uif));
  case XED_ICLASS_FXSAVE:
  case XED_ICLASS_FXSAVE64:
    return liftFXState(/*save=*/true, inst.getIClass() == XED_ICLASS_FXSAVE64);
  case XED_ICLASS_FXRSTOR:
  case XED_ICLASS_FXRSTOR64:
    return liftFXState(/*save=*/false,
                       inst.getIClass() == XED_ICLASS_FXRSTOR64);
  case XED_ICLASS_XSAVE:
  case XED_ICLASS_XSAVE64:
    return liftSaveState(SaveKind::Standard,
                         inst.getIClass() == XED_ICLASS_XSAVE64);
  case XED_ICLASS_XSAVEOPT:
  case XED_ICLASS_XSAVEOPT64:
    return liftSaveState(SaveKind::Optimized,
                         inst.getIClass() == XED_ICLASS_XSAVEOPT64);
  case XED_ICLASS_XSAVEC:
  case XED_ICLASS_XSAVEC64:
    return liftSaveState(SaveKind::Compact,
                         inst.getIClass() == XED_ICLASS_XSAVEC64);
  case XED_ICLASS_XSAVES:
  case XED_ICLASS_XSAVES64:
    return liftSaveState(SaveKind::Supervisor,
                         inst.getIClass() == XED_ICLASS_XSAVES64);
  case XED_ICLASS_XRSTOR:
  case XED_ICLASS_XRSTOR64:
    return liftRestoreState(/*supervisor=*/false,
                            inst.getIClass() == XED_ICLASS_XRSTOR64);
  case XED_ICLASS_XRSTORS:
  case XED_ICLASS_XRSTORS64:
    return liftRestoreState(/*supervisor=*/true,
                            inst.getIClass() == XED_ICLASS_XRSTORS64);
  case XED_ICLASS_ARPL:
    return liftAdjustPrivilege();
  case XED_ICLASS_LLDT:
  case XED_ICLASS_LTR:
    return liftSystemDescriptor();
  case XED_ICLASS_LAR:
  case XED_ICLASS_LSL:
  case XED_ICLASS_VERR:
  case XED_ICLASS_VERW:
    return liftDescriptorQuery();
  case XED_ICLASS_XTEST: {
    Value active = b.load(inst.arch->transactional);
    Value flags = inst.arch->rflags;
    Value zero = b.constant(flags.getType(), 0);
    Value zf = b.constant(flags.getType(), 1 << x86::ZFAttr::getBitPosition());
    return b.store(flags, mergeArithmeticFlags(b.select(active, zero, zf)))
        .getInstruction();
  }
  case XED_ICLASS_XBEGIN:
    return b.create<x86::BeginTransaction>(readOperand(0)).getInstruction();
  case XED_ICLASS_XABORT:
    return b.create<x86::AbortTransaction>(readOperand(0)).getInstruction();
  case XED_ICLASS_XEND:
    return b.create<x86::EndTransaction>().getInstruction();
  case XED_ICLASS_XSUSLDTRK:
    return b.create<x86::SuspendTracking>().getInstruction();
  case XED_ICLASS_XRESLDTRK:
    return b.create<x86::ResumeTracking>().getInstruction();
  case XED_ICLASS_HLT: {
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    return guardTransfer(privileged, [&] { b.create<x86::Halt>(); });
  }
  case XED_ICLASS_MONITOR:
  case XED_ICLASS_MONITORX:
  case XED_ICLASS_UMONITOR:
  case XED_ICLASS_MWAIT:
  case XED_ICLASS_MWAITX:
    return liftMonitor();
  case XED_ICLASS_UMWAIT:
  case XED_ICLASS_TPAUSE:
    return liftTimedWait();
  case XED_ICLASS_HRESET: {
    // The encoded immediate is ignored. Every requested component must
    // be enabled in IA32_HRESET_ENABLE before any component is reset.
    Value reg = b.create<x86::MSR>(RefType::get(b.getI64Type()),
                                   b.constant(b.getI32Type(), 0x17da));
    Value mask = b.load(inst.arch->eax);
    Value enabled = b.trunc(b.getI32Type(), b.load(reg));
    Value allowed = b.eq(b.bitAnd(mask, enabled), mask);
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    return guardTransfer(b.bitAnd(privileged, allowed),
                         [&] { b.create<x86::ResetHistory>(mask); });
  }
  case XED_ICLASS_PTWRITE:
    return b.create<x86::TraceWrite>(readOperand(0)).getInstruction();
  case XED_ICLASS_ENDBR32:
  case XED_ICLASS_ENDBR64:
  case XED_ICLASS_RDSSPD:
  case XED_ICLASS_RDSSPQ:
    return liftCETRead();
  case XED_ICLASS_INCSSPD:
  case XED_ICLASS_INCSSPQ:
    return liftIncSSP();
  case XED_ICLASS_WRSSD:
  case XED_ICLASS_WRSSQ:
    return liftShadowStore(/*user=*/false);
  case XED_ICLASS_WRUSSD:
  case XED_ICLASS_WRUSSQ:
    return liftShadowStore(/*user=*/true);
  case XED_ICLASS_SETSSBSY:
    return liftShadowBusy(/*set=*/true);
  case XED_ICLASS_CLRSSBSY:
    return liftShadowBusy(/*set=*/false);
  case XED_ICLASS_RSTORSSP:
    return liftRestoreSSP();
  case XED_ICLASS_SAVEPREVSSP:
    return liftSavePrevSSP();
  case XED_ICLASS_BNDLDX:
  case XED_ICLASS_BNDSTX:
    return liftBoundTable();
  case XED_ICLASS_BNDMOV:
  case XED_ICLASS_BNDMK:
    return liftBoundMove();
  case XED_ICLASS_BNDCL:
  case XED_ICLASS_BNDCU:
  case XED_ICLASS_BNDCN:
    return liftBoundCheck();
  case XED_ICLASS_RDMSRLIST:
  case XED_ICLASS_WRMSRLIST:
    return liftMSRList();
  case XED_ICLASS_INVPCID:
  case XED_ICLASS_INVLPG:
  case XED_ICLASS_INVLPGA:
  case XED_ICLASS_INVLPGB:
  case XED_ICLASS_TLBSYNC:
    return liftPageInvalidation();
  case XED_ICLASS_ENQCMD:
  case XED_ICLASS_ENQCMDS:
    return liftEnqueue();
  case XED_ICLASS_SENDUIPI:
    return liftSendUserInterrupt();
  case XED_ICLASS_LWPINS:
  case XED_ICLASS_LWPVAL: {
    // Both records contain the instruction address and the low half
    // of the immediate. The first GPR fills a full qword in the record.
    Value value = readOperand(0);
    if (value.getType() != b.getI64Type())
      value = b.zext(b.getI64Type(), value);
    Value data = readOperand(1);
    Value address = b.constant(b.getI64Type(), inst.loc.getOffset());
    auto tag =
        std::get<IntegerAttr>(operands.inputs[2]).getValue().getZExtValue();
    Value id = b.constant(b.getI16Type(), tag & 0xffff);
    if (inst.getIClass() == XED_ICLASS_LWPVAL)
      return b.create<x86::SampleProfileValue>(id, data, address, value)
          .getInstruction();
    return writeCarry(b.create<x86::InsertProfileEvent>(b.getI1Type(), id, data,
                                                        address, value));
  }
  case XED_ICLASS_LLWPCB:
  case XED_ICLASS_SLWPCB: {
    Value base = inst.arch->dsbase
                     ? Value(b.zext(b.getI64Type(), b.load(inst.arch->dsbase)))
                     : Value(b.constant(b.getI64Type(), 0));
    if (inst.getIClass() == XED_ICLASS_LLWPCB)
      return b.create<x86::ConfigureProfile>(readOperand(0), base)
          .getInstruction();
    Type type = getStorage(operands.outputs.front()).getType();
    return writeOperand(0, b.create<x86::FlushProfile>(type, base));
  }
  case XED_ICLASS_VMCLEAR:
  case XED_ICLASS_VMPTRLD:
  case XED_ICLASS_VMPTRST:
  case XED_ICLASS_VMXON:
  case XED_ICLASS_VMXOFF:
    return liftVMCSPointer();
  case XED_ICLASS_VMREAD: {
    Value field = readOperand(0);
    auto read = b.create<x86::ReadVMCS>(b.getI2Type(), field.getType(),
                                        b.load(inst.arch->vmcs), field);
    // A failed field lookup must not even probe the destination.
    Value ok = b.eq(read.getStatus(), b.constant(b.getI2Type(), 0));
    return b
        .create<scf::If>(
            ok,
            [&](OpBuilder &, Location) { writeOperand(0, read.getValue()); })
        .getInstruction();
  }
  case XED_ICLASS_VMWRITE: {
    Value source =
        operands.memory.elementType ? getInputStorage(1) : readOperand(1);
    return b
        .create<x86::WriteVMCS>(b.getI2Type(), b.load(inst.arch->vmcs),
                                readOperand(0), source)
        .getInstruction();
  }
  case XED_ICLASS_INVEPT:
  case XED_ICLASS_INVVPID:
    return liftVMXInvalidation();
  case XED_ICLASS_VMCALL:
    return b.create<x86::CallMonitor>(b.getI2Type(), b.load(inst.arch->vmcs))
        .getInstruction();
  case XED_ICLASS_VMLAUNCH:
  case XED_ICLASS_VMRESUME: {
    UnitAttr resume;
    if (inst.getIClass() == XED_ICLASS_VMRESUME)
      resume = b.getUnitAttr();
    return b
        .create<x86::EnterGuest>(b.getI2Type(), b.load(inst.arch->vmcs), resume)
        .getInstruction();
  }
  case XED_ICLASS_VMFUNC: {
    Value function = b.load(inst.arch->eax);
    auto type = b.getI32Type();
    return guardFeature(b.ult(function, b.constant(type, 64)), [&] {
      // Only function zero (EPTP switching) is defined. Within the
      // 64-function space, an unavailable request causes a VM exit.
      Value index = b.load(inst.arch->ecx);
      Value eligible = b.bitAnd(b.eq(function, b.constant(type, 0)),
                                b.ult(index, b.constant(type, 512)));
      b.create<x86::SwitchEPT>(b.load(inst.arch->vmcs),
                               b.trunc(b.getIntegerType(9), index), eligible);
    });
  }
  case XED_ICLASS_VMMCALL: {
    Value ghcb;
    if (operands.guestExit)
      ghcb = loadMSR(0xc0010130);
    return b.create<x86::SVMCall>(ghcb).getInstruction();
  }
  case XED_ICLASS_VMRUN:
  case XED_ICLASS_VMLOAD:
  case XED_ICLASS_VMSAVE:
    return liftVMCB();
  case XED_ICLASS_PVALIDATE:
  case XED_ICLASS_RMPADJUST:
  case XED_ICLASS_PSMASH:
  case XED_ICLASS_RMPUPDATE:
    return liftReverseMap();
  case XED_ICLASS_PBNDKB:
    return liftBindKey();
  case XED_ICLASS_PCONFIG:
    return liftPlatformConfig();
  case XED_ICLASS_SKINIT:
    return liftSecureInit();
  case XED_ICLASS_GETSEC:
    return liftGetSec();
  case XED_ICLASS_ENCLV:
    return liftEnclaveVirtualization();
  case XED_ICLASS_ENCLU:
    return liftEnclaveUser();
  case XED_ICLASS_ENCLS:
    return liftEnclaveSupervisor();
  case XED_ICLASS_TDCALL:
    return liftTDCall();
  case XED_ICLASS_SEAMCALL:
    return liftSEAMCall();
  case XED_ICLASS_SEAMRET:
    return guardSEAMRoot([&] {
      b.create<x86::ReturnFromSEAM>(b.getI2Type(), b.load(inst.arch->vmcs),
                                    b.load(inst.arch->seam_loader));
    });
  case XED_ICLASS_SEAMOPS:
    return liftSEAMOps();
  case XED_ICLASS_RDPMC: {
    Value counter = b.create<x86::PerformanceCounter>(
        RefType::get(b.getI64Type()), b.load(inst.arch->ecx));
    return writeEDXEAX(b.load(counter));
  }
  case XED_ICLASS_RDPRU: {
    Value reg = b.create<x86::ProcessorRegister>(RefType::get(b.getI64Type()),
                                                 b.load(inst.arch->ecx));
    return writeEDXEAX(b.load(reg));
  }
  case XED_ICLASS_RDTSC:
    return writeEDXEAX(b.load(inst.arch->tsc));
  case XED_ICLASS_RDTSCP: {
    Instruction *read =
        writeEDXEAX(b.load(inst.arch->tsc), b.load(inst.arch->tsc_aux));
    read->setAttr("x86.ordering", b.getAttr<x86::AfterLoadsAttr>());
    return read;
  }
  case XED_ICLASS_RDPID: {
    Type type = getStorage(operands.outputs[0]).getType();
    Value id = b.load(inst.arch->tsc_aux);
    if (type != id.getType())
      id = b.zext(type, id);
    return writeOperand(0, id);
  }
  case XED_ICLASS_CPUID: {
    auto leaf = b.load(inst.arch->eax);
    auto subleaf = b.load(inst.arch->ecx);
    Value signature;
    if (inst.arch->features.microcodeUpdate)
      signature = b.create<x86::MSR>(
          RefType::get(b.getI64Type()),
          b.constant(b.getI32Type(), x86::CPUID::biosSignID));
    return b.create<x86::CPUID>(leaf, subleaf, signature).getInstruction();
  }
  default:
    return b.emitError() << "cannot lift " << inst.getIFormName();
  }
}

FailureOr<Instruction *>
X86::DecodedInstruction::lift(OpBuilder &builder) const {
  return InstructionStream(*arch).lift(*this, builder);
}

FailureOr<Instruction *>
X86::InstructionStream::lift(const DecodedInstruction &inst,
                             OpBuilder &builder) {
  if (builder.getContext() != arch.getContext())
    return emitError(inst.loc, "cannot lift into a different context");
  if (inst.arch != &arch)
    return emitError(inst.loc,
                     "cannot mix architectures in one instruction stream");
  auto result = Lifter(inst, builder, *this).lift();
  if (failed(result))
    return failure();
  auto flags = inst.getFlags();
  if (!flags ||
      (flags.getWrittenFlags().empty() && flags.getUndefinedFlags().empty()))
    return result;

  conditions.clear();
  // Carry rotates truncate a wider result and word-sized double shifts
  // select the source at the width boundary. Look through either wrapper
  // for the shift that actually carries this instruction's flag effects.
  Instruction *conditionalShift = nullptr;
  if (flags.isConditional()) {
    for (Instruction *op : llvm::depth_first(*result)) {
      if (isa<Shl, LShr, AShr, FShl, FShr>(op) &&
          cast<FlagsInterface>(op).getFlagsAttr() == flags) {
        conditionalShift = op;
        break;
      }
    }
  }

  // A group of unconditional stores can consume multiple results of the
  // same outer expression. Only expressions in the enclosing scope can
  // supply a flag to the next instruction.
  SmallVector<Instruction *, 2> roots;
  if (auto group = dyn_cast<scf::ExecuteRegion>(*result)) {
    for (Instruction &op : group.getRegion().front())
      if (auto store = dyn_cast<Store>(&op))
        if (Instruction *source = store.getSource().getOwner())
          if (source->getParentRegion() == group->getParentRegion())
            roots.push_back(source);
  } else {
    roots.push_back(*result);
  }
  // A conditional region may update a flag without providing an expression
  // that can be used outside it. Read the architectural state at the join.
  SmallVector<Attribute, 8> regionWrites;
  if ((*result)->getNumRegions())
    for (Instruction *op : llvm::depth_first(*result))
      if (op->getParentRegion() != (*result)->getParentRegion())
        if (auto effects = dyn_cast<FlagsInterface>(op))
          llvm::append_range(regionWrites, effects.getWrittenFlags());
  auto record = [&](Attribute flag, bool undefined) {
    auto &state = writers[flag];
    // A runtime shift count may be zero. Preserve the previous writer
    // without materializing either expression until a condition uses it.
    if (conditionalShift) {
      state.conditional.push_back(conditionalShift);
      return;
    }
    state.conditional.clear();
    if (undefined) {
      state.writer = nullptr;
      return;
    }
    auto writer = findReachingFlagWrite(roots, flag);
    if (!writer && llvm::is_contained(regionWrites, flag)) {
      state.writer.reset();
      return;
    }
    state.writer = writer ? writer.getInstruction() : nullptr;
  };
  for (Attribute flag : flags.getWrittenFlags())
    if (!llvm::is_contained(flags.getUndefinedFlags(), flag))
      record(flag, /*undefined=*/false);
  for (Attribute flag : flags.getUndefinedFlags())
    record(flag, /*undefined=*/true);
  return result;
}
