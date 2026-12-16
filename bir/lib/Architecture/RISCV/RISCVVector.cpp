//===- RISCVVector.cpp - Vector configuration and typed inputs ------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "RISCVLift.h"

using namespace bir;
using namespace bir::riscv;

namespace {
enum VectorCSR : unsigned {
  FFlags = 0x001,
  FRM = 0x002,
  VStart = 0x008,
  VXSAT = 0x009,
  VL = 0xc20,
  VType = 0xc21
};
} // namespace

Value RISCV::getInputView(Value input, Type type) const {
  if (!llvm::isa<VectorType>(type) || vectorRegisters.empty())
    return {};
  ArrayRef<Value> scalars = isFloatLike(type) ? ArrayRef<Value>(fpRegisters)
                                              : ArrayRef<Value>(registers);
  if (!llvm::is_contained(vectorRegisters, input) &&
      !llvm::is_contained(scalars, input))
    return {};
  // A scalar supplies uniform lanes at SEW. Its storage retains the XLEN
  // or FLEN type. A floating-point view reads a NaN-boxed scalar at SEW.
  Value &view = inputViews[{input, type}];
  if (!view)
    view = Value::createInputView(input, type);
  return view;
}

void RISCV::getStateEffects(
    Instruction *op,
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const {
  if (vectorRegisters.empty())
    return;
  auto read = [&](Value place) {
    effects.emplace_back(MemoryEffects::Read::get(), place);
  };
  auto write = [&](Value place) {
    effects.emplace_back(MemoryEffects::Write::get(), place);
  };
  if (llvm::isa<VectorConfigurationInterface>(op)) {
    write(getCSR(VL));
    write(getCSR(VType));
    write(getCSR(VStart));
    return;
  }
  // A group reference represents simultaneous access to its members.
  // Resolve the reference before storage analysis assigns a memory version.
  if (auto load = dyn_cast<LoadOpInterface>(op)) {
    if (auto group = load.getSource().getOwner<VectorGroup>()) {
      llvm::erase_if(effects, [&](auto &effect) {
        return effect.getValue() == load.getSource();
      });
      for (Value input : group.getRegisters())
        read(input);
    }
    return;
  }
  auto store = dyn_cast<StoreOpInterface>(op);
  if (!store || !llvm::isa<VectorType>(store.getSource().getType()))
    return;
  Value dest = store.getDestination();
  if (op->hasAttr("riscv.whole")) {
    // Whole-register accesses ignore VL. VSTART may preserve a prefix.
    read(getCSR(VStart));
    if (auto group = dest.getOwner<VectorGroup>()) {
      llvm::erase_if(effects,
                     [&](auto &effect) { return effect.getValue() == dest; });
      for (Value input : group.getRegisters()) {
        read(input);
        write(input);
      }
    } else if (!dest.getOwner())
      read(dest);
    if (auto load = store.getSource().getOwner<LoadOpInterface>();
        load && !dest.getOwner<MemoryReferenceOpInterface>() &&
        !load.getSource().getOwner<MemoryReferenceOpInterface>())
      read(getCSR(VType));
    write(getCSR(VStart));
    return;
  }
  // With a runtime SEW, the register and its view can have identical
  // types. Assembly can therefore name the register directly. Check for
  // an explicit VSTART update on the source before adding implicit effects.
  if (!dest.getOwner() &&
      !llvm::is_contained(vectorRegisters, dest.getStorage()))
    return;
  if (dest.getOwner() && !dest.getOwner<MemoryReferenceOpInterface>())
    return;
  auto sourceEffects = store.getSource().getOwner<MemoryEffectOpInterface>();
  if (sourceEffects &&
      sourceEffects.getEffectOnValue<MemoryEffects::Write>(getCSR(VStart)))
    return;
  read(getCSR(VL));
  if (!op->hasAttr("riscv.packed_mask"))
    read(getCSR(VType));
  read(getCSR(VStart));
  if (Instruction *source = store.getSource().getOwner()) {
    // Only active lanes contribute exceptions or saturation. Neither
    // operation can clear status accrued by earlier instructions.
    if (source->hasAttr("ssat") || source->hasAttr("usat")) {
      read(getCSR(VXSAT));
      write(getCSR(VXSAT));
    }
    bool rounded = source->hasAttr("dynamicRounding");
    if ((rounded || op->hasAttr("riscv.fflags")) && getCSR(FFlags)) {
      if (rounded)
        read(getCSR(FRM));
      read(getCSR(FFlags));
      write(getCSR(FFlags));
    }
  }
  if (auto mask = op->getAttrOfType<StringAttr>("mask"))
    for (Value input : vectorRegisters)
      if (input.getName() == mask.getValue())
        read(input);
  // VSTART and the undisturbed policies can preserve old elements.
  if (!dest.getOwner())
    read(dest);
  write(getCSR(VStart));
  if (auto load = store.getSource().getOwner<LoadOpInterface>())
    if (auto *ref = load.getSource().getOwner();
        ref && ref->getAttr("riscv.fault_only_first"))
      write(getCSR(VL));
}

VectorType LifterBase::vectorType() {
  if (!lanes)
    lanes = b.getVectorType({VectorType::kDynamic}, b.getNoneType());
  return lanes;
}

LogicalResult LifterBase::useFloatLanes() {
  // Only this instruction interprets SEW as a floating-point format.
  // A subsequent integer instruction can use the same vector configuration.
  auto shape = vectorType().getShape();
  Type element;
  if (auto bits = dyn_cast<IntegerType>(lanes.getElementType())) {
    unsigned width = bits.getWidth();
    const ISA &isa = arch.getISA();
    if (width == 8 || (width == 16 && !isa.hasExtension(Extension::Zvfh)) ||
        (width == 64 && !isa.hasExtension(Extension::Zve64d)))
      return emitError(inst.loc)
             << "reserved floating-point encoding for SEW=" << width;
    element = FloatType::get(b.getContext(), width);
  } else {
    element = DynamicFloatType::get(b.getContext());
  }
  lanes = b.getVectorType(shape, element);
  return success();
}

Instruction *LifterBase::configureVector(bool immediateAVL,
                                         bool registerLayout) {
  Value avl;
  if (immediateAVL)
    avl = imm(rs1);
  else if (rs1)
    avl = x(rs1);
  else if (!rd)
    avl = b.load(csr(VL));

  lanes = {};
  Value layout;
  IntegerAttr lmul, unsupported;
  UnitAttr tail, mask;
  if (registerLayout)
    layout = x(rs2);
  else {
    unsigned raw = field(immediateAVL ? 29 : 30, 20);
    unsigned sew = 8u << ((raw >> 3) & 7);
    int exponent = llvm::SignExtend32<3>(raw);
    unsigned elen = arch.getISA().hasExtension(Extension::Zve64x) ? 64 : 32;
    // VLEN constrains capacity only when the machine specifies it exactly.
    // The active length may still be smaller than that capacity.
    unsigned bits = arch.getVLen();
    unsigned group = exponent < 0 ? bits >> -exponent : bits << exponent;
    if (raw > 255 || exponent == -4 || sew > elen || (bits && group < sew))
      unsupported = b.getI16IntegerAttr(raw);
    else {
      lmul = b.getI8IntegerAttr(exponent);
      if (raw & 64)
        tail = b.getUnitAttr();
      if (raw & 128)
        mask = b.getUnitAttr();
      int64_t capacity = bits ? int64_t(group / sew) : VectorType::kDynamic;
      lanes = b.getVectorType({capacity}, b.getIntegerType(sew));
    }
  }
  return writeX(b.create<VectorLength>(word, avl, layout,
                                       TypeAttr::get(vectorType()), lmul, tail,
                                       mask, unsupported));
}

Value LifterBase::scalarRead(unsigned index, Type type) {
  if (!index)
    return b.constant(type, 0);
  return b.load(arch.getInputView(arch.getX(index), type));
}

Value LifterBase::vectorMask(unsigned index) {
  return b.load(arch.getInputView(arch.getV(index), getMaskType(vectorType())));
}

Value LifterBase::highSignedUnsigned(Value lhs, Value rhs) {
  // A negative signed factor is its unsigned value minus 2^SEW. That
  // correction subtracts one copy of rhs from the high half alone.
  Value zero = b.constant(lhs.getType(), 0);
  Value high = b.muluiExtended(lhs, rhs).getHigh();
  return b.sub(high, b.select(b.slt(lhs, zero), rhs, zero));
}

Value LifterBase::carryOut(Value lhs, Value rhs, Value carry, bool subtract) {
  Value result = subtract ? lhs : Value(b.add(lhs, rhs));
  Value overflow = b.ult(result, subtract ? rhs : lhs);
  if (!carry)
    return overflow;
  // A carry-in only changes the outgoing bit at the unsigned boundary.
  Value boundary = subtract ? rhs : Value(b.constant(lhs.getType(), -1));
  return b.bitOr(overflow, b.bitAnd(carry, b.eq(result, boundary)));
}

Value LifterBase::rotate(Value input, Value count, bool left) {
  if (left)
    return b.fshl(input, input, count);
  return b.fshr(input, input, count);
}

Instruction *LifterBase::assign(Value place, Value value, bool masked) {
  auto store = b.store(place, value);
  if (masked) {
    auto shape = cast<VectorType>(value.getType()).getShape().take_front();
    auto type = b.getVectorType(shape, b.getI1Type());
    store.setMaskAttr(StringAttr::get(arch.getV(0).getName(), type));
  }
  return store;
}

Value LifterBase::vectorGroup(unsigned base, unsigned count, VectorType row) {
  if (count == 1)
    return arch.getInputView(arch.getV(base), row);
  SmallVector<Value, 8> registers;
  for (unsigned index = base; index < base + count; ++index)
    registers.push_back(arch.getInputView(arch.getV(index), row));
  auto type =
      b.getVectorType({count, row.getShape().front()}, row.getElementType());
  return b.create<VectorGroup>(RefType::get(type), registers);
}

Instruction *LifterBase::moveGroup(unsigned count) {
  Type element = vectorType().getElementType();
  int64_t extent = VectorType::kDynamic;
  if (auto bits = dyn_cast<IntegerType>(element); bits && arch.getVLen())
    extent = arch.getVLen() / bits.getWidth();
  auto row = b.getVectorType({extent}, element);
  auto copy = b.store(vectorGroup(rd, count, row),
                      b.load(vectorGroup(rs2, count, row)));
  copy->setAttr("riscv.whole", b.getUnitAttr());
  return copy;
}

Instruction *LifterBase::transferGroup(unsigned count, unsigned width,
                                       bool store) {
  int64_t extent =
      arch.getVLen() ? int64_t(arch.getVLen() / width) : VectorType::kDynamic;
  auto row = b.getVectorType({extent}, b.getIntegerType(width));
  Value group = vectorGroup(rd, count, row);
  Value memory = b.deref(getElementTypeOrSelf(group.getType()), x(rs1));
  auto copy =
      store ? b.store(memory, b.load(group)) : b.store(group, b.load(memory));
  copy->setAttr("riscv.whole", b.getUnitAttr());
  return copy;
}

Instruction *LifterBase::transferMask(bool store) {
  // A packed predicate occupies ceil(VL/8) bytes, regardless of SEW.
  auto type = b.getVectorType({VectorType::kDynamic}, b.getI1Type());
  Value reg = arch.getInputView(arch.getV(rd), type);
  Value memory = b.deref(type, x(rs1));
  auto copy =
      store ? b.store(memory, b.load(reg)) : b.store(reg, b.load(memory));
  copy->setAttr("riscv.packed_mask", b.getUnitAttr());
  return copy;
}

Instruction *LifterBase::vectorMemory(unsigned width, bool store) {
  unsigned mode = field(27, 26);
  VectorType type = vectorType();
  auto shape = type.getShape();
  Value address, stride;
  if (mode & 1) {
    // An indexed transfer encodes the offset width. The data still uses SEW.
    auto addresses = b.getVectorType(shape, word);
    auto offsets = b.getVectorType(shape, b.getIntegerType(width));
    Value index = b.load(arch.getInputView(arch.getV(rs2), offsets));
    if (width < word.getWidth())
      index = b.zext(addresses, index);
    address = b.add(scalarRead(rs1, addresses), index);
  } else {
    address = x(rs1);
    type = b.getVectorType(shape, b.getIntegerType(width));
    if (mode == 2)
      stride = x(rs2);
  }
  unsigned fields = field(31, 29) + 1;
  if (fields != 1)
    type = b.getVectorType({shape.front(), fields}, type.getElementType());
  auto memory = b.create<Deref>(RefType::get(type), address, stride);
  if (mode == 3)
    memory->setAttr("riscv.ordered", b.getUnitAttr());
  if (mode == 0 && rs2 == 16)
    memory->setAttr("riscv.fault_only_first", b.getUnitAttr());
  Value reg = arch.getInputView(arch.getV(rd), type);
  bool masked = !field(25, 25);
  if (store)
    return assign(memory, b.load(reg), masked);
  return assign(reg, b.load(memory), masked);
}
