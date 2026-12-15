//===- X87.cpp - Lift x87 floating-point instructions ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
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

  /// New values use tag 00 for normal, 01 for zero and 10 for special.
  void write(Value slot, Value value, Value present = {}) {
    set(slot, value);
    auto code = [&](unsigned bits) { return b.constant(b.getI2Type(), bits); };
    Value special =
        b.select(b.isFPClass(value, llvm::fcZero), code(1), code(2));
    Value kind = b.select(b.isFPClass(value, llvm::fcNormal), code(0), special);
    if (present)
      kind = b.select(present, kind, code(3));
    set(tag(slot), kind);
  }

  void push(Value value, Value knownTag = {}) {
    // The slot below the old top becomes ST(0) after the store.
    if (knownTag) {
      set(arch.st[7], value);
      set(arch.ftag[7], knownTag);
    } else {
      write(arch.st[7], value);
    }
    set(arch.ftop, b.sub(b.load(arch.ftop), 1));
    clearC1();
  }

  void copy(Value dest, Value src) {
    set(dest, b.load(src));
    set(tag(dest), b.load(tag(src)));
  }

  /// FNINIT and FNSAVE leave the data slots intact but mark them empty.
  void reset() {
    set(arch.fcw, b.constant(b.getI16Type(), 0x037f));
    set(arch.fsw, b.constant(b.getI16Type(), 0));
    set(arch.ftw, b.constant(b.getI16Type(), 0xffff));
    for (Value reg : {arch.fop, arch.fip, arch.fdp, arch.fcs, arch.fds})
      set(reg, b.constant(reg.getType(), 0));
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

/// All signed integer memory operands fit exactly in the 64-bit significand.
Value X86::Lifter::readX87Operand(unsigned index) {
  Value value = readOperand(index);
  if (isa<IntegerType>(value.getType()))
    return b.sitofp(b.getF80Type(), value);
  if (value.getType() != b.getF80Type())
    return b.extf(b.getF80Type(), value);
  return value;
}

/// The x87 rounds its internal constants according to RC. Construct the
/// two adjacent encodings in extended precision, without a host double.
Instruction *X86::Lifter::liftX87Constant(StringRef spelling,
                                          bool nearestIsUpper) {
  auto type = b.getF80Type();
  APFloat lower(type.getFloatSemantics(), spelling);
  APFloat upper = lower;
  Value mode = getRoundingMode();
  Value roundUp;
  if (nearestIsUpper) {
    lower.next(/*nextDown=*/true);
    // Both nearest and toward positive infinity have RC[0] clear.
    roundUp = b.eq(b.trunc(b.getI1Type(), mode), b.constant(b.getI1Type(), 0));
  } else {
    upper.next(/*nextDown=*/false);
    roundUp = b.eq(mode, b.constant(b.getI2Type(), 2));
  }
  Value result = b.select(roundUp, b.constant(b.getFloatAttr(type, upper)),
                          b.constant(b.getFloatAttr(type, lower)));
  StackUpdate update(b, *inst.arch);
  update.push(result, b.constant(b.getI2Type(), 0));
  return update.commit();
}

Instruction *X86::Lifter::liftX87Compare(bool quiet, bool writeFlags) {
  const X86 &arch = *inst.arch;
  StackUpdate update(b, arch);
  auto compare = [&](Value lhs, Value rhs, FlagWriteAttrInterface flags = {}) {
    auto lt = b.lt(lhs, rhs, flags);
    if (quiet)
      lt->setAttr("x86.quiet", b.getUnitAttr());
    return lt;
  };
  if (writeFlags) {
    // Keep the flag producer before the stack update. After a pop a
    // subsequent condition must not reread the operands at their new TOP.
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      compare(readX87Operand(0), readX87Operand(1),
              b.getAttr<x86::CompareFlagsAttr>());
      update.clearC1();
      update.commit(operands.x87Pops);
    });
  }

  Value lhs = readX87Operand(0);
  Value rhs;
  if (inst.getIClass() == XED_ICLASS_FTST)
    rhs = b.constant(b.getF80Type(), 0.0);
  else
    rhs = readX87Operand(1);
  // C0 and C3 include the unordered case. C2 distinguishes it from both
  // less-than and equality, just as PF does for FCOMI.
  Value unordered =
      b.bitOr(b.isFPClass(lhs, llvm::fcNan), b.isFPClass(rhs, llvm::fcNan));
  auto equal = b.eq(lhs, rhs);
  if (quiet)
    equal->setAttr("x86.quiet", b.getUnitAttr());
  update.set(arch.fc0, b.bitOr(compare(lhs, rhs), unordered));
  update.clearC1();
  update.set(arch.fc2, unordered);
  update.set(arch.fc3, b.bitOr(equal, unordered));
  return update.commit(operands.x87Pops);
}

Instruction *X86::Lifter::liftX87Trigonometric() {
  const X86 &arch = *inst.arch;
  Value x = readX87Operand(0);
  // Finite arguments outside (-2^63, 2^63) set C2 and leave the entire
  // stack untouched. In particular FPTAN and FSINCOS must skip the push.
  Value inRange = b.bitAnd(b.lt(b.constant(b.getF80Type(), -0x1p63), x),
                           b.lt(x, b.constant(b.getF80Type(), 0x1p63)));
  Value special = b.isFPClass(x, llvm::fcNan | llvm::fcInf);
  auto evaluate = [&](OpBuilder &, Location) {
    StackUpdate update(b, arch);
    Value mode = getRoundingMode();
    switch (inst.getIClass()) {
    case XED_ICLASS_FSIN:
      update.write(arch.st[0], b.sin(x, mode));
      break;
    case XED_ICLASS_FCOS:
      update.write(arch.st[0], b.cos(x, mode));
      break;
    case XED_ICLASS_FSINCOS:
      update.write(arch.st[0], b.sin(x, mode));
      update.push(b.cos(x, mode));
      break;
    case XED_ICLASS_FPTAN:
      update.write(arch.st[0], b.tan(x, mode));
      update.push(b.constant(b.getF80Type(), 1.0),
                  b.constant(b.getI2Type(), 0));
      break;
    default:
      llvm_unreachable("expected an x87 trigonometric instruction");
    }
    update.set(arch.fc2, b.constant(b.getI1Type(), 0));
    update.commit();
  };
  return b.create<scf::If>(b.bitOr(inRange, special), evaluate,
                           [&](OpBuilder &, Location) {
                             b.store(arch.fc2, b.constant(b.getI1Type(), 1));
                           });
}

Instruction *X86::Lifter::liftX87Decimal(bool store) {
  const X86 &arch = *inst.arch;
  auto packed = b.getIntegerType(80);
  auto digits = b.getVectorType({18}, b.getI4Type());
  auto wide = b.getVectorType({18}, b.getI64Type());
  // The low 72 bits are 18 little-endian decimal digits. The high bit
  // carries the sign independently of the magnitude, even for zero.
  Value ten = b.constant(wide, 10);
  Value places = b.ipowi(ten, b.create<vector::Step>(wide));
  Value signMask = b.constant(b.getIntegerAttr(packed, APInt::getSignMask(80)));
  if (!store) {
    Value input = readOperand(0);
    Value nibbles = b.bitcast(digits, b.trunc(b.getIntegerType(72), input));
    Value terms = b.mul(b.zext(wide, nibbles), places);
    Value magnitude =
        b.create<vector::Reduction>(vector::CombiningKind::ADD, terms);
    Value bits = b.bitcast(packed, b.uitofp(b.getF80Type(), magnitude));
    Value result =
        b.bitcast(b.getF80Type(), b.bitOr(bits, b.bitAnd(input, signMask)));
    Value zero = b.eq(magnitude, b.constant(b.getI64Type(), 0));
    StackUpdate update(b, arch);
    update.push(result, b.zext(b.getI2Type(), zero));
    return update.commit();
  }

  Value input = readX87Operand(0);
  Value sign = b.bitAnd(b.bitcast(packed, input), signMask);
  Value integer = b.fptosi(b.getI64Type(), input, getRoundingMode());
  Value zero = b.constant(b.getI64Type(), 0);
  Value magnitude =
      b.select(b.slt(integer, zero), b.sub(zero, integer), integer);
  // Invalid fptosi results are INT64_MIN. Their unsigned magnitude also
  // fails the decimal bound, including NaNs and infinities.
  Value limit = b.constant(b.getI64Type(), 1'000'000'000'000'000'000);
  // Both the converted and indefinite values use this reference.
  Value dest = getStorage(operands.outputs[0]);
  auto write = [&](Value value) {
    StackUpdate update(b, arch);
    update.set(dest, value);
    update.commit(operands.x87Pops);
  };
  auto convert = [&](OpBuilder &, Location) {
    Value all = b.create<vector::Broadcast>(wide, magnitude);
    Value digit = b.remui(b.divui(all, places), ten);
    Value bits = b.bitcast(b.getIntegerType(72), b.trunc(digits, digit));
    write(b.bitOr(sign, b.zext(packed, bits)));
  };
  auto invalid = [&](OpBuilder &, Location) {
    Value masked = b.trunc(b.getI1Type(), b.load(arch.fcw));
    b.create<scf::If>(
        masked,
        [&](OpBuilder &, Location) {
          b.store(arch.fsw,
                  b.bitOr(b.load(arch.fsw), b.constant(b.getI16Type(), 1)));
          write(b.constant(
              b.getIntegerAttr(packed, APInt::getHighBitsSet(80, 18))));
        },
        [&](OpBuilder &, Location) {
          // Set IE, ES and B. The fault leaves the stack and memory untouched.
          b.store(arch.fsw, b.bitOr(b.load(arch.fsw),
                                    b.constant(b.getI16Type(), 0x8081)));
        });
  };
  return b.create<scf::If>(b.ult(magnitude, limit), convert, invalid);
}

Instruction *X86::Lifter::liftX87Remainder(bool nearest) {
  const X86 &arch = *inst.arch;
  Value x = readX87Operand(0), y = readX87Operand(1);
  auto fp = b.getF80Type();
  auto bits = b.getIntegerType(80);
  auto zero = b.constant(b.getI1Type(), 0);
  auto finish = [&](Value remainder, Value quotient, bool partial) {
    StackUpdate update(b, arch);
    update.write(arch.st[0], remainder);
    auto bit = [&](unsigned index) -> Value {
      if (!quotient)
        return zero;
      if (index == 0)
        return b.trunc(b.getI1Type(), quotient);
      Value shift = b.constant(quotient.getType(), index);
      return b.trunc(b.getI1Type(), b.lshr(quotient, shift));
    };
    update.set(arch.fc0, bit(2));
    update.set(arch.fc1, bit(0));
    update.set(arch.fc2, b.constant(b.getI1Type(), partial));
    update.set(arch.fc3, bit(1));
    update.commit();
  };
  auto special = [&](OpBuilder &, Location) {
    // A finite dividend modulo infinity and zero modulo a nonzero
    // divisor both preserve the dividend, including the sign of zero.
    Value invalid =
        b.bitOr(b.isFPClass(x, llvm::fcInf), b.isFPClass(y, llvm::fcZero));
    Value indefinite = b.constant(
        b.getFloatAttr(fp, APFloat::getQNaN(fp.getFloatSemantics(), true)));
    Value result = b.select(invalid, indefinite, x);
    finish(propagateNaN(x, propagateNaN(y, result)), {}, false);
  };
  auto reduce = [&](OpBuilder &, Location) {
    auto magnitude = [&](Value value) -> Value {
      Value mask =
          b.constant(b.getIntegerAttr(bits, APInt::getSignedMaxValue(80)));
      return b.bitcast(fp, b.bitAnd(b.bitcast(bits, value), mask));
    };
    Value a = magnitude(x);
    Value d = b.sub(b.frexp(x).getExponent(), b.frexp(y).getExponent());
    auto step = [&](Value divisor, bool partial) {
      // The quotient is smaller than 2^64. Directed division toward zero
      // cannot round it across an integer boundary in the f80 format.
      // FMA then recovers the exact residue without rounding the product.
      Value ratio = b.div(a, divisor, b.constant(b.getI2Type(), 3));
      ratio.getOwner()->setAttr("x86.sae", b.getUnitAttr());
      Value q = b.fptoui(b.getI64Type(), ratio);
      q.getOwner()->setAttr("x86.sae", b.getUnitAttr());
      Value r = b.fma(b.uitofp(fp, q), negate(divisor), a);
      if (nearest && !partial) {
        // Compare the distances to consecutive multiples. On an exact
        // tie, select the even quotient.
        Value other = b.sub(divisor, r);
        Value tie = b.bitAnd(b.eq(other, r), b.trunc(b.getI1Type(), q));
        Value up = b.bitOr(b.lt(other, r), tie);
        r = b.select(up, negate(other), r);
        q = b.add(q, b.zext(b.getI64Type(), up));
      }
      Value sign =
          b.bitAnd(b.bitcast(bits, x),
                   b.constant(b.getIntegerAttr(bits, APInt::getSignMask(80))));
      Value result = b.bitcast(fp, b.bitXor(b.bitcast(bits, r), sign));
      finish(result, partial ? Value() : q, partial);
    };
    b.create<scf::If>(
        b.slt(d, b.constant(bits, 64)),
        [&](OpBuilder &, Location) { step(magnitude(y), false); },
        [&](OpBuilder &, Location) {
          // Reduce 32 + (D mod 32) bits. The omitted quotient bits form
          // whole groups of 32 and cannot change the final low three bits.
          Value groups =
              b.constant(b.getIntegerAttr(bits, APInt::getBitsSetFrom(80, 5)));
          Value scale = b.bitAnd(b.sub(d, 32), groups);
          step(b.ldexp(magnitude(y), scale), true);
        });
  };
  auto ordinary = llvm::fcNormal | llvm::fcSubnormal;
  return b.create<scf::If>(
      b.bitAnd(b.isFPClass(x, ordinary), b.isFPClass(y, ordinary)), reduce,
      special);
}

/// Lay out the seven environment words in units of bits. Real mode splits
/// each pointer around the opcode or a reserved field. Protected mode
/// stores an offset and a selector instead. Both directions use the same
/// layout, including the 16-bit operand-size override in long mode.
Instruction *X86::Lifter::liftX87Environment(bool save, bool includeStack) {
  const X86 &arch = *inst.arch;
  auto type = cast<IntegerType>(operands.memory.elementType);
  unsigned header = type.getWidth() - (includeStack ? 8 * 80 : 0);
  assert((header == 112 || header == 224) && "invalid x87 environment size");
  unsigned word = header / 7;
  struct Field {
    Value reg;
    unsigned offset, width;
    // The high part of a real-mode address begins at bit 12 of the
    // following word. The 14-byte image retains 20 address bits.
    unsigned highWidth = 0;
  };
  SmallVector<Field, 8> fields = {
      {arch.fcw, 0, 16}, {arch.fsw, word, 16}, {arch.ftw, 2 * word, 16}};
  if (arch.isRealMode()) {
    unsigned highWidth = word == 16 ? 4 : 16;
    fields.push_back({arch.fip, 3 * word, 16, highWidth});
    fields.push_back({arch.fop, 4 * word, 11});
    fields.push_back({arch.fdp, 5 * word, 16, highWidth});
  } else {
    fields.push_back({arch.fip, 3 * word, word});
    fields.push_back({arch.fcs, 4 * word, 16});
    if (word == 32)
      fields.push_back({arch.fop, 4 * word + 16, 11});
    fields.push_back({arch.fdp, 5 * word, word});
    fields.push_back({arch.fds, 6 * word, 16});
  }

  Value memory = getStorage(&operands.memory);
  StackUpdate update(b, arch);
  if (save) {
    Value image;
    auto insert = [&](Value value, unsigned offset, unsigned width) {
      auto part = b.getIntegerType(width);
      if (value.getType() != part)
        value = b.trunc(part, value);
      value = b.zext(type, value);
      if (offset)
        value = b.shl(value, b.constant(type, offset));
      if (image)
        value = b.bitOr(image, value);
      image = value;
    };
    for (auto field : fields) {
      Value value = b.load(field.reg);
      insert(value, field.offset, field.width);
      if (field.highWidth)
        insert(b.lshr(value, b.constant(value.getType(), 16)),
               field.offset + word + 12, field.highWidth);
    }
    if (includeStack)
      for (unsigned i = 0; i < 8; ++i)
        insert(b.bitcast(b.getIntegerType(80), b.load(arch.st[i])),
               header + 80 * i, 80);
    update.set(memory, image);
    if (includeStack)
      update.reset();
    else
      update.set(arch.fcw,
                 b.bitOr(b.load(arch.fcw), b.constant(b.getI16Type(), 0x3f)));
    return update.commit();
  }

  Value image = b.load(memory);
  auto extract = [&](unsigned offset, unsigned width) -> Value {
    Value value = image;
    if (offset)
      value = b.lshr(value, b.constant(type, offset));
    return b.trunc(b.getIntegerType(width), value);
  };
  for (auto field : fields) {
    Type dest = field.reg.getType();
    Value value = extract(field.offset, field.width);
    if (value.getType() != dest)
      value = b.zext(dest, value);
    if (field.highWidth) {
      Value high = extract(field.offset + word + 12, field.highWidth);
      value = b.bitOr(value, b.shl(b.zext(dest, high), b.constant(dest, 16)));
    }
    update.set(field.reg, value);
  }
  if (!includeStack)
    return update.commit();

  // The data area is in logical stack order. Restore TOP before resolving
  // the eight destinations, while retaining the tags from the image.
  return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
    update.commit();
    StackUpdate slots(b, arch);
    for (unsigned i = 0; i < 8; ++i)
      slots.set(arch.st[i],
                b.bitcast(b.getF80Type(), extract(header + 80 * i, 80)));
    slots.commit();
  });
}

/// Transfer just the defined fields of the 512-byte FX image. The extended
/// pointer format changes FIP and FDP, independently of the XMM bank size.
/// The software area at bytes 464 through 511 is never touched.
Instruction *X86::Lifter::liftFXState(bool save, bool widePointers) {
  const X86 &arch = *inst.arch;
  Value base = operands.memory.getAddress(b, arch.getLinearAddressType());
  auto field = [&](unsigned offset, Type type) {
    Value address = offset ? Value(b.add(base, offset)) : base;
    return b.deref(type, address);
  };
  auto transfer = [&](Value mxcsr) {
    StackUpdate update(b, arch);
    auto move = [&](unsigned offset, Value reg, IntegerType storage = {}) {
      Value slot = field(offset, storage ? Type(storage) : reg.getType());
      Value value = b.load(save ? reg : slot);
      if (storage && storage != reg.getType()) {
        auto source = cast<IntegerType>(value.getType());
        auto dest = save ? storage : cast<IntegerType>(reg.getType());
        if (source.getWidth() < dest.getWidth())
          value = b.zext(dest, value);
        else
          value = b.trunc(dest, value);
      }
      update.set(save ? slot : reg, value);
    };
    move(0, arch.fcw);
    move(2, arch.fsw);
    move(6, arch.fop, b.getI16Type());
    if (widePointers) {
      move(8, arch.fip);
      move(16, arch.fdp);
    } else {
      move(8, arch.fip, b.getI32Type());
      move(12, arch.fcs);
      move(16, arch.fdp, b.getI32Type());
      move(20, arch.fds);
    }
    Value tags = field(4, b.getI8Type());
    if (save) {
      // Abridged FTW has one bit per physical register, set for all
      // nonempty tags. The data slots themselves are in logical order.
      auto pairs = b.getVectorType({8}, b.getI2Type());
      Value empty =
          b.eq(b.bitcast(pairs, b.load(arch.ftw)), b.constant(pairs, 3));
      Value bits = b.bitcast(b.getI8Type(), empty);
      update.set(tags, b.bitXor(bits, b.constant(b.getI8Type(), -1)));
      move(24, arch.mxcsr);
      move(28, arch.mxcsrMask);
      for (unsigned i = 0; i < 8; ++i)
        move(32 + 16 * i, arch.st[i]);
    } else {
      update.set(arch.mxcsr, mxcsr);
    }
    for (unsigned i = 0; i < arch.getNumVEXRegisters(); ++i) {
      auto reg = save ? std::get<Operands::Storage>(operands.inputs[i])
                      : operands.outputs[i];
      move(160 + 16 * i, getStorage(reg));
    }
    update.commit();
    if (save)
      return;

    // FSW has restored TOP. Rotate physical occupancy into logical order
    // and reconstruct each nonempty tag from the restored value.
    Value occupancy = b.load(tags);
    Value top = b.zext(b.getI8Type(), b.load(arch.ftop));
    Value present = b.fshr(occupancy, occupancy, top);
    StackUpdate slots(b, arch);
    for (unsigned i = 0; i < 8; ++i) {
      Value bit = present;
      if (i)
        bit = b.lshr(present, b.constant(b.getI8Type(), i));
      Value value = b.load(field(32 + 16 * i, b.getF80Type()));
      slots.write(arch.st[i], value, b.trunc(b.getI1Type(), bit));
    }
    slots.commit();
  };

  Value low = b.bitAnd(base, b.constant(base.getType(), 15));
  return guardTransfer(b.eq(low, b.constant(base.getType(), 0)), [&] {
    if (save)
      return transfer({});
    // Validate the image against the executing processor's mask. The
    // mask in the image describes the processor that saved it.
    Value mxcsr = b.load(field(24, b.getI32Type()));
    Value allowed = b.bitAnd(mxcsr, b.load(arch.mxcsrMask));
    guardTransfer(b.eq(mxcsr, allowed), [&] { transfer(mxcsr); });
  });
}

FailureOr<Instruction *> X86::Lifter::liftX87() {
  const X86 &arch = *inst.arch;
  StackUpdate update(b, arch);
  auto moveIf =
      [&](FlagConditionAttrInterface predicate) -> FailureOr<Instruction *> {
    auto condition = stream.getCondition(b, predicate);
    if (failed(condition))
      return b.emitError("cannot resolve condition for ")
             << inst.getIFormName();
    Value src = getStorage(std::get<Operands::Storage>(operands.inputs.back()));
    Value dst = arch.st[0];
    update.set(dst, b.select(*condition, b.load(src), b.load(dst)));
    update.set(arch.ftag[0], b.select(*condition, b.load(update.tag(src)),
                                      b.load(arch.ftag[0])));
    return update.commit();
  };
  auto arithmetic = [&](Value result) {
    result.getOwner()->setAttr("x86.precision",
                               b.getAttr<x86::FCWPrecisionAttr>());
    update.write(getStorage(operands.outputs[0]), result);
    return update.commit(operands.x87Pops);
  };
  switch (inst.getIClass()) {
  case XED_ICLASS_FADD:
  case XED_ICLASS_FADDP:
  case XED_ICLASS_FIADD:
    return arithmetic(
        b.add(readX87Operand(0), readX87Operand(1), getRoundingMode()));
  case XED_ICLASS_FSUB:
  case XED_ICLASS_FSUBP:
  case XED_ICLASS_FISUB:
    return arithmetic(
        b.sub(readX87Operand(0), readX87Operand(1), getRoundingMode()));
  case XED_ICLASS_FSUBR:
  case XED_ICLASS_FSUBRP:
  case XED_ICLASS_FISUBR:
    return arithmetic(
        b.sub(readX87Operand(1), readX87Operand(0), getRoundingMode()));
  case XED_ICLASS_FMUL:
  case XED_ICLASS_FMULP:
  case XED_ICLASS_FIMUL:
    return arithmetic(
        b.mul(readX87Operand(0), readX87Operand(1), getRoundingMode()));
  case XED_ICLASS_FDIV:
  case XED_ICLASS_FDIVP:
  case XED_ICLASS_FIDIV:
    return arithmetic(
        b.div(readX87Operand(0), readX87Operand(1), getRoundingMode()));
  case XED_ICLASS_FDIVR:
  case XED_ICLASS_FDIVRP:
  case XED_ICLASS_FIDIVR:
    return arithmetic(
        b.div(readX87Operand(1), readX87Operand(0), getRoundingMode()));
  case XED_ICLASS_FSQRT:
    return arithmetic(b.sqrt(readX87Operand(0), getRoundingMode()));
  case XED_ICLASS_FRNDINT:
    update.write(arch.st[0], b.rint(readX87Operand(0), getRoundingMode()));
    return update.commit();
  case XED_ICLASS_FLDZ:
    update.push(b.constant(b.getF80Type(), 0.0), b.constant(b.getI2Type(), 1));
    return update.commit();
  case XED_ICLASS_FLD1:
    update.push(b.constant(b.getF80Type(), 1.0), b.constant(b.getI2Type(), 0));
    return update.commit();
  case XED_ICLASS_FLDPI:
    return liftX87Constant("3.14159265358979323846264338327950");
  case XED_ICLASS_FLDL2T:
    return liftX87Constant("3.32192809488736234787031942948939",
                           /*nearestIsUpper=*/false);
  case XED_ICLASS_FLDL2E:
    return liftX87Constant("1.44269504088896340735992468100189");
  case XED_ICLASS_FLDLG2:
    return liftX87Constant("0.30102999566398119521373889472449");
  case XED_ICLASS_FLDLN2:
    return liftX87Constant("0.69314718055994530941723212145818");
  case XED_ICLASS_FLD:
  case XED_ICLASS_FILD: {
    auto src = std::get<Operands::Storage>(operands.inputs[0]);
    Value tag;
    if (auto slot = dyn_cast<Value>(src))
      tag = b.load(update.tag(slot));
    update.push(readX87Operand(0), tag);
    return update.commit();
  }
  case XED_ICLASS_FST:
  case XED_ICLASS_FSTP:
  case XED_ICLASS_FSTPNCE:
  case XED_ICLASS_FIST:
  case XED_ICLASS_FISTP:
  case XED_ICLASS_FISTTP: {
    Value dest = getStorage(operands.outputs[0]);
    if (auto ref = dyn_cast<RefType>(dest.getType())) {
      Type type = ref.getElementType();
      Value value = b.load(arch.st[0]);
      if (isa<IntegerType>(type)) {
        bool truncate = inst.getIClass() == XED_ICLASS_FISTTP;
        value = b.fptosi(type, value, truncate ? Value() : getRoundingMode());
        if (truncate)
          update.clearC1();
      } else if (type != value.getType()) {
        value = b.truncf(type, value, getRoundingMode());
      }
      update.set(dest, value);
    } else {
      update.copy(dest, arch.st[0]);
    }
    return update.commit(operands.x87Pops);
  }
  case XED_ICLASS_FCMOVB:
    return moveIf(b.getAttr<x86::BelowAttr>());
  case XED_ICLASS_FCMOVE:
    return moveIf(b.getAttr<x86::EqualAttr>());
  case XED_ICLASS_FCMOVBE:
    return moveIf(b.getAttr<x86::BelowEqualAttr>());
  case XED_ICLASS_FCMOVU:
    return moveIf(b.getAttr<x86::ParityAttr>());
  case XED_ICLASS_FCMOVNB:
    return moveIf(b.getAttr<x86::AboveEqualAttr>());
  case XED_ICLASS_FCMOVNE:
    return moveIf(b.getAttr<x86::NotEqualAttr>());
  case XED_ICLASS_FCMOVNBE:
    return moveIf(b.getAttr<x86::AboveAttr>());
  case XED_ICLASS_FCMOVNU:
    return moveIf(b.getAttr<x86::NoParityAttr>());
  case XED_ICLASS_FTST:
  case XED_ICLASS_FCOM:
  case XED_ICLASS_FCOMP:
  case XED_ICLASS_FCOMPP:
  case XED_ICLASS_FICOM:
  case XED_ICLASS_FICOMP:
    return liftX87Compare(/*quiet=*/false, /*writeFlags=*/false);
  case XED_ICLASS_FUCOM:
  case XED_ICLASS_FUCOMP:
  case XED_ICLASS_FUCOMPP:
    return liftX87Compare(/*quiet=*/true, /*writeFlags=*/false);
  case XED_ICLASS_FCOMI:
  case XED_ICLASS_FCOMIP:
    return liftX87Compare(/*quiet=*/false, /*writeFlags=*/true);
  case XED_ICLASS_FUCOMI:
  case XED_ICLASS_FUCOMIP:
    return liftX87Compare(/*quiet=*/true, /*writeFlags=*/true);
  case XED_ICLASS_FCHS:
  case XED_ICLASS_FABS: {
    // Change only the sign bit. The tag and the NaN payload survive.
    Value value = readX87Operand(0);
    if (inst.getIClass() == XED_ICLASS_FCHS) {
      value = negate(value);
    } else {
      auto bits = b.getIntegerType(80);
      Value magnitude =
          b.constant(b.getIntegerAttr(bits, APInt::getSignedMaxValue(80)));
      value = b.bitcast(b.getF80Type(),
                        b.bitAnd(b.bitcast(bits, value), magnitude));
    }
    update.set(arch.st[0], value);
    update.clearC1();
    return update.commit();
  }
  case XED_ICLASS_FXAM: {
    Value value = readX87Operand(0);
    Value bits = b.bitcast(b.getIntegerType(80), value);
    auto bit = [&](unsigned index) {
      return b.trunc(b.getI1Type(),
                     b.lshr(bits, b.constant(bits.getType(), index)));
    };
    // Empty slots report 101 in C3:C2:C0. An unsupported encoding with
    // a nonzero exponent and no explicit integer bit reports 000. In
    // both cases C1 still reports the raw sign bit.
    Value empty = b.eq(b.load(arch.ftag[0]), b.constant(b.getI2Type(), 3));
    Value integer = bit(63);
    Value exceptional = b.isFPClass(value, llvm::fcNan | llvm::fcInf);
    Value nonzero = b.isFPClass(value, llvm::fcNormal | llvm::fcInf);
    Value denormal = b.isFPClass(value, llvm::fcSubnormal);
    Value small = b.isFPClass(value, llvm::fcZero | llvm::fcSubnormal);
    update.set(arch.fc0, b.bitOr(empty, b.bitAnd(integer, exceptional)));
    update.set(arch.fc1, bit(79));
    update.set(arch.fc2,
               b.select(empty, b.constant(b.getI1Type(), 0),
                        b.bitOr(denormal, b.bitAnd(integer, nonzero))));
    update.set(arch.fc3, b.bitOr(empty, small));
    return update.commit();
  }
  case XED_ICLASS_FXTRACT: {
    Value value = readX87Operand(0);
    auto parts = b.frexp(value);
    // FXTRACT normalizes into [1, 2). The old top receives the exponent
    // and becomes ST(1) once the significand has been pushed.
    update.write(arch.st[0], getUnbiasedExponent(value, parts.getExponent()));
    update.push(b.mul(parts.getFraction(), 2.0));
    return update.commit();
  }
  case XED_ICLASS_FSCALE:
    update.write(arch.st[0],
                 scaleByPowerOfTwo(readX87Operand(0), readX87Operand(1)));
    return update.commit();
  case XED_ICLASS_F2XM1:
    update.write(arch.st[0], b.exp2m1(readX87Operand(0), getRoundingMode()));
    return update.commit();
  case XED_ICLASS_FYL2X:
  case XED_ICLASS_FYL2XP1: {
    Value x = readX87Operand(0);
    Value mode = getRoundingMode();
    Value log;
    if (inst.getIClass() == XED_ICLASS_FYL2XP1)
      log = b.log2p1(x, mode);
    else
      log = b.log2(x, mode);
    update.write(arch.st[1], b.mul(readX87Operand(1), log, mode));
    return update.commit(operands.x87Pops);
  }
  case XED_ICLASS_FSIN:
  case XED_ICLASS_FCOS:
  case XED_ICLASS_FSINCOS:
  case XED_ICLASS_FPTAN:
    return liftX87Trigonometric();
  case XED_ICLASS_FPATAN:
    update.write(arch.st[1], b.atan2(readX87Operand(1), readX87Operand(0),
                                     getRoundingMode()));
    return update.commit(operands.x87Pops);
  case XED_ICLASS_FWAIT: {
    // ES is set when an unmasked x87 exception is pending. WAIT delivers
    // the deferred floating-point error before the next instruction.
    Value pending = b.trunc(
        b.getI1Type(), b.lshr(b.load(arch.fsw), b.constant(b.getI16Type(), 7)));
    return b
        .create<scf::If>(pending,
                         [&](OpBuilder &, Location) {
                           b.trap(b.constant(b.getI8Type(), 16));
                         })
        .getInstruction();
  }
  case XED_ICLASS_FBLD:
    return liftX87Decimal(/*store=*/false);
  case XED_ICLASS_FBSTP:
    return liftX87Decimal(/*store=*/true);
  case XED_ICLASS_FPREM:
  case XED_ICLASS_FPREM1:
    return liftX87Remainder(inst.getIClass() == XED_ICLASS_FPREM1);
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
  case XED_ICLASS_FNINIT:
    update.reset();
    return update.commit();
  case XED_ICLASS_FNSTENV:
    return liftX87Environment(/*save=*/true, /*includeStack=*/false);
  case XED_ICLASS_FLDENV:
    return liftX87Environment(/*save=*/false, /*includeStack=*/false);
  case XED_ICLASS_FNSAVE:
    return liftX87Environment(/*save=*/true, /*includeStack=*/true);
  case XED_ICLASS_FRSTOR:
    return liftX87Environment(/*save=*/false, /*includeStack=*/true);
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
