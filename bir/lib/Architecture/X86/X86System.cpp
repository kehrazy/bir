//===- X86System.cpp - Lift X86 system instructions -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "IL/X86Flags.h"
#include "X86Lift.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

/// Both halves must come from the same observation of a changing counter.
Instruction *X86::Lifter::writeEDXEAX(Value value, Value auxiliary) {
  const X86 &arch = *inst.arch;
  Value low = b.trunc(b.getI32Type(), value);
  Value high =
      b.trunc(b.getI32Type(), b.lshr(value, b.constant(b.getI64Type(), 32)));
  if (auxiliary)
    return b.parallelStore({arch.eax, arch.edx, arch.ecx},
                           {low, high, auxiliary});
  return b.parallelStore({arch.eax, arch.edx}, {low, high});
}

/// Legacy forms transfer EDX:EAX and select the register with ECX.
/// Explicit forms always put the index before the value in the input list.
Instruction *X86::Lifter::liftMSR(bool write, bool user) {
  const X86 &arch = *inst.arch;
  bool implicit = operands.inputs.empty();
  Value index = implicit ? Value(b.load(arch.ecx)) : readOperand(0);
  auto type = RefType::get(b.getI64Type());
  Value ref;
  if (user) {
    if (index.getType() != b.getI64Type())
      index = b.zext(b.getI64Type(), index);
    ref = b.create<x86::UserMSR>(type, index);
  } else {
    ref = b.create<x86::MSR>(type, index);
  }
  if (!write) {
    Value value = b.load(ref);
    return implicit ? writeEDXEAX(value) : writeOperand(0, value);
  }
  Value value =
      implicit ? join(b.load(arch.edx), b.load(arch.eax)) : readOperand(1);
  auto store = b.store(ref, value);
  if (inst.getIClass() == XED_ICLASS_WRMSRNS)
    store->setAttr("x86.ordering", b.getAttr<x86::NonSerializingAttr>());
  return store;
}

/// RCX is both the selection mask and the restart state. Retire the
/// lowest selected entry only after the entire transfer has succeeded.
Instruction *X86::Lifter::liftMSRList() {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  Value indices = b.load(arch.rsi);
  Value values = b.load(arch.rdi);
  Value aligned = b.eq(b.bitAnd(b.bitOr(indices, values), b.constant(word, 7)),
                       b.constant(word, 0));
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardTransfer(b.bitAnd(privileged, aligned), [&] {
    b.create<scf::While>(
        [&](OpBuilder &, Location) {
          b.create<scf::Condition>(
              b.ult(b.constant(word, 0), b.load(arch.rcx)));
        },
        [&](OpBuilder &, Location) {
          Value pending = b.load(arch.rcx);
          Value offset = b.mul(b.cttz(pending), 8);
          Value number = b.load(b.deref(word, b.add(indices, offset)));
          Value valid = b.ult(number, b.constant(word, uint64_t(1) << 32));
          guardTransfer(valid, [&] {
            Value msr = b.create<x86::MSR>(RefType::get(word),
                                           b.trunc(b.getI32Type(), number));
            Value data = b.deref(word, b.add(values, offset));
            if (inst.getIClass() == XED_ICLASS_WRMSRLIST) {
              auto store = b.store(msr, b.load(data));
              store->setAttr("x86.ordering",
                             b.getAttr<x86::NonSerializingAttr>());
            } else {
              b.store(data, b.load(msr));
            }
            b.store(arch.rcx, b.bitAnd(pending, b.sub(pending, 1)));
          });
        });
  });
}

Instruction *X86::Lifter::liftMachineStatus() {
  Value cr0 = inst.arch->cr0, old = b.load(cr0);
  Type type = cr0.getType();
  if (inst.getIClass() == XED_ICLASS_SMSW) {
    // Memory receives only the low word. A register can read all of CR0.
    Type dest = getElementTypeOrSelf(getStorage(operands.outputs[0]).getType());
    if (dest != type)
      old = b.trunc(dest, old);
    return writeOperand(0, old);
  }
  if (inst.getIClass() == XED_ICLASS_CLTS)
    return b.store(cr0, b.bitAnd(old, b.constant(type, ~8)));

  // LMSW replaces TS, EM and MP. It can set PE but cannot clear it.
  Value source = b.zext(type, readOperand(0));
  Value bits = b.bitAnd(source, b.constant(type, 15));
  return b.store(cr0, b.bitOr(b.bitAnd(old, b.constant(type, ~14)), bits));
}

/// Raise #GP on invalid inputs before committing any part of the transfer.
Instruction *X86::Lifter::guardTransfer(Value valid,
                                        llvm::function_ref<void()> transfer) {
  return b.create<scf::If>(
      valid, [&](OpBuilder &, Location) { transfer(); },
      [&](OpBuilder &, Location) { b.trap(b.constant(b.getI8Type(), 13)); });
}

Instruction *X86::Lifter::liftExtendedControl(bool write) {
  const X86 &arch = *inst.arch;
  Value index = b.load(arch.ecx);
  Value zero = b.eq(index, b.constant(b.getI32Type(), 0));
  if (write) {
    // XCR0 is the only writable index. Its x87 bit must stay set.
    Value low = b.load(arch.eax);
    Value valid = b.bitAnd(zero, b.trunc(b.getI1Type(), low));
    return guardTransfer(
        valid, [&] { b.store(arch.xcr0, join(b.load(arch.edx), low)); });
  }

  // XGETBV(1) reports only enabled components in use. It does not read
  // a second control register.
  Value valid = b.ult(index, b.constant(b.getI32Type(), 2));
  return guardTransfer(valid, [&] {
    Value enabled = b.load(arch.xcr0);
    Value active = b.bitAnd(enabled, b.load(arch.xinuse));
    writeEDXEAX(b.select(zero, enabled, active));
  });
}

Instruction *X86::Lifter::liftProtectionKeys(bool write) {
  const X86 &arch = *inst.arch;
  Value reserved = b.load(arch.ecx);
  if (write)
    reserved = b.bitOr(reserved, b.load(arch.edx));
  Value zero = b.constant(b.getI32Type(), 0);
  return guardTransfer(b.eq(reserved, zero), [&] {
    if (write)
      b.store(arch.pkru, b.load(arch.eax));
    else
      b.parallelStore({arch.eax, arch.edx}, {b.load(arch.pkru), zero});
  });
}

Value X86::Lifter::getPrivilegeLevel() {
  if (inst.arch->isRealMode())
    return b.constant(b.getI2Type(), 0);
  return b.trunc(b.getI2Type(), b.load(inst.arch->cs));
}

Value X86::Lifter::getIOPrivilegeLevel(Value flags) {
  Value shift = b.constant(flags.getType(), x86::IOPLAttr::getBitPosition());
  return b.trunc(b.getI2Type(), b.lshr(flags, shift));
}

Instruction *X86::Lifter::liftPopFlags() {
  Value sp = inst.arch->getStackPointer();
  Value offset = b.load(sp);
  Value image = b.load(getStackSlot(offset));
  Value old = b.load(inst.arch->rflags);
  Type type = old.getType();
  if (image.getType() != type)
    image = b.zext(type, image);
  auto effects =
      x86::getPoppedFlags(b.getContext(), operands.stackType.getWidth());
  // Only ring zero may change IOPL. Permission to change IF uses the
  // incoming IOPL, even if this same instruction will replace it.
  int64_t writable = 0;
  for (Attribute flag : effects.getWrittenFlags())
    if (!isa<x86::IOPLAttr, x86::IFAttr, x86::RFAttr>(flag))
      writable |= 1LL << x86::FlagsAttr::getRFlagsBit(flag);
  Value cpl = getPrivilegeLevel();
  Value privileged = b.eq(cpl, b.constant(b.getI2Type(), 0));
  Value restricted = b.ult(getIOPrivilegeLevel(old), cpl);
  Value iopl = b.constant(type, 3 << x86::IOPLAttr::getBitPosition());
  Value interrupts = b.constant(type, 1 << x86::IFAttr::getBitPosition());
  Value mask = b.bitOr(b.constant(type, writable),
                       b.select(privileged, iopl, b.constant(type, 0)));
  mask = b.bitOr(mask, b.select(restricted, b.constant(type, 0), interrupts));
  // RF clears on completion. VM, VIP and VIF keep their original values.
  Value rf = b.constant(type, 1 << x86::RFAttr::getBitPosition());
  Value preserve = b.bitXor(b.bitOr(mask, rf), b.constant(type, -1));
  Value result =
      b.bitOr(b.bitAnd(old, preserve), b.bitAnd(image, mask), effects);
  Value next = b.add(offset, operands.stackType.getWidth() / 8);
  return b.parallelStore({sp, inst.arch->rflags}, {next, result});
}

Instruction *X86::Lifter::liftInterruptFlag(bool enable) {
  Value flags = inst.arch->rflags, old = b.load(flags);
  auto update = [&](Attribute flag) -> Instruction * {
    int64_t bit = 1LL << x86::FlagsAttr::getRFlagsBit(flag);
    SmallVector<Attribute, 2> reads;
    if (!inst.arch->isRealMode())
      reads.push_back(b.getAttr<x86::IOPLAttr>());
    if (enable && isa<x86::VIFAttr>(flag))
      reads.push_back(b.getAttr<x86::VIPAttr>());
    auto effects =
        x86::FlagsAttr::get(b.getContext(), reads, {flag}, {}, false);
    if (!enable)
      return b.store(flags,
                     b.bitAnd(old, b.constant(old.getType(), ~bit), effects));
    Value next = b.bitOr(old, b.constant(old.getType(), bit), effects);
    auto store = b.store(flags, next);
    if (isa<x86::IFAttr>(flag))
      store->setAttr("x86.interrupt_shadow",
                     b.getAttr<x86::InterruptShadowAttr>());
    return store;
  };

  auto interrupt = b.getAttr<x86::IFAttr>();
  if (inst.arch->isRealMode())
    return update(interrupt);

  // Protected-mode virtual interrupts redirect an unprivileged update
  // to VIF. STI must fault if a virtual interrupt is already pending.
  Value cpl = getPrivilegeLevel();
  Value restricted = b.ult(getIOPrivilegeLevel(old), cpl);
  return b.create<scf::If>(
      restricted,
      [&](OpBuilder &, Location) {
        Value cr4 = b.load(inst.arch->cr4);
        Value pvi =
            b.trunc(b.getI1Type(), b.lshr(cr4, b.constant(cr4.getType(), 1)));
        Value allowed = b.bitAnd(b.eq(cpl, b.constant(b.getI2Type(), 3)), pvi);
        if (enable) {
          Value pending = x86::extractFlag(b, old, b.getAttr<x86::VIPAttr>());
          allowed =
              b.bitAnd(allowed, b.eq(pending, b.constant(b.getI1Type(), 0)));
        }
        guardTransfer(allowed, [&] { update(b.getAttr<x86::VIFAttr>()); });
      },
      [&](OpBuilder &, Location) { update(interrupt); });
}

Value X86::Lifter::getEnabledComponents(bool supervisor) {
  Value enabled = b.load(inst.arch->xcr0);
  if (!supervisor)
    return enabled;
  // IA32_XSS selects supervisor components independently of XCR0.
  Value xss = b.create<x86::MSR>(RefType::get(b.getI64Type()),
                                 b.constant(b.getI32Type(), 0xda0));
  return b.bitOr(enabled, b.load(xss));
}

Value X86::Lifter::getStateAreaAddress() {
  return operands.memory.getAddress(b, inst.arch->getLinearAddressType());
}

Value X86::Lifter::checkStateArea(Value base, bool supervisor) {
  Type type = base.getType();
  Value low = b.bitAnd(base, b.constant(type, 63));
  Value aligned = b.eq(low, b.constant(type, 0));
  if (!supervisor)
    return aligned;
  return b.bitAnd(aligned,
                  b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0)));
}

/// The request mask selects the layout even when initial or unmodified
/// state needs no payload. Standard images retain unrequested header bits.
Instruction *X86::Lifter::liftSaveState(SaveKind kind, bool widePointers) {
  const X86 &arch = *inst.arch;
  bool supervisor = kind == SaveKind::Supervisor;
  bool compact = supervisor || kind == SaveKind::Compact;
  bool modified = supervisor || kind == SaveKind::Optimized;
  Value base = getStateAreaAddress();
  return guardTransfer(checkStateArea(base, supervisor), [&] {
    auto type = b.getI64Type();
    Value pair = join(b.load(arch.edx), b.load(arch.eax));
    Value requested = b.bitAnd(pair, getEnabledComponents(supervisor));
    Value area = b.deref(b.getI8Type(), base);
    Value state = b.deref(type, b.add(base, 512));
    Value active = b.load(arch.xinuse);
    Value layout;
    if (compact) {
      // A non-default MXCSR forces the SSE payload even when the XMM
      // registers are all at their initial values.
      Value initial =
          b.eq(b.load(arch.mxcsr), b.constant(b.getI32Type(), 0x1f80));
      Value sse = b.select(initial, b.constant(type, 0), b.constant(type, 2));
      active = b.bitOr(active, sse);
      layout = b.bitOr(requested, b.constant(type, INT64_MIN));
    } else {
      layout = b.constant(type, 0);
      // Standard format always saves the MXCSR pair when SSE or AVX
      // was requested. This includes XSAVEOPT with an empty payload mask.
      Value mask = b.bitAnd(requested, b.constant(type, 6));
      b.create<scf::If>(
          b.ult(b.constant(type, 0), mask), [&](OpBuilder &, Location) {
            b.parallelStore({b.deref(b.getI32Type(), b.add(base, 24)),
                             b.deref(b.getI32Type(), b.add(base, 28))},
                            {b.load(arch.mxcsr), b.load(arch.mxcsrMask)});
          });
    }
    Value present = b.bitAnd(requested, active);
    Value selected = kind == SaveKind::Standard ? requested : present;
    b.create<x86::SaveComponents>(area, selected, layout,
                                  modified ? b.getUnitAttr() : UnitAttr(),
                                  widePointers ? b.getUnitAttr() : UnitAttr());
    if (compact) {
      Value format = b.deref(type, b.add(base, 520));
      b.parallelStore({state, format}, {present, layout});
    } else {
      Value keep = b.bitXor(requested, b.constant(type, -1));
      b.store(state, b.bitOr(b.bitAnd(b.load(state), keep), present));
    }
  });
}

/// Validate the header before touching the payloads. Compacted images
/// reserve all 48 bytes after XCOMP_BV. Standard images check only the
/// first eight of those bytes and require XCOMP_BV itself to be zero.
Instruction *X86::Lifter::liftRestoreState(bool supervisor, bool widePointers) {
  const X86 &arch = *inst.arch;
  Value base = getStateAreaAddress();
  return guardTransfer(checkStateArea(base, supervisor), [&] {
    auto field = [&](unsigned offset, unsigned width = 64) -> Value {
      return b.load(b.deref(b.getIntegerType(width), b.add(base, offset)));
    };
    auto subset = [&](Value a, Value mask) -> Value {
      return b.eq(b.bitAnd(a, mask), a);
    };
    Value zero = b.constant(b.getI64Type(), 0);
    Value enabled = getEnabledComponents(supervisor);
    Value present = field(512), layout = field(520);
    Value compact = b.slt(layout, zero);
    auto checkCompact = [&]() -> Value {
      Value format = b.bitAnd(layout, b.constant(b.getI64Type(), INT64_MAX));
      Value masks = b.bitAnd(subset(format, enabled), subset(present, format));
      Value reserved = field(528, 384);
      return b.bitAnd(masks, b.eq(reserved, b.constant(reserved.getType(), 0)));
    };
    Value valid;
    if (supervisor) {
      valid = b.bitAnd(compact, checkCompact());
    } else {
      auto check = b.create<scf::If>(
          compact,
          [&](OpBuilder &, Location) { b.create<scf::Yield>(checkCompact()); },
          [&](OpBuilder &, Location) {
            Value reserved = b.bitOr(layout, field(528));
            Value ok = b.bitAnd(b.eq(reserved, zero), subset(present, enabled));
            b.create<scf::Yield>(ok);
          });
      valid = check.getResult(0);
    }
    guardTransfer(valid, [&] {
      Value pair = join(b.load(arch.edx), b.load(arch.eax));
      Value requested = b.bitAnd(pair, enabled);
      Value loaded = b.bitAnd(requested, present);
      Value initialized = b.bitXor(requested, loaded);
      Value area = b.deref(b.getI8Type(), base);
      b.create<x86::RestoreComponents>(area, loaded, initialized, layout,
                                       widePointers ? b.getUnitAttr()
                                                    : UnitAttr());
    });
  });
}

/// An immediate pointer has two operands. A memory pointer is a single
/// packed load with the selector above the variable-width offset.
std::pair<Value, Value> X86::Lifter::readFarPointer() {
  Value ptr = readOperand(0);
  if (operands.inputs.size() == 2)
    return {readOperand(1), ptr};
  unsigned width = cast<IntegerType>(ptr.getType()).getWidth() - 16;
  Value shift = b.constant(ptr.getType(), width);
  Value selector = b.trunc(b.getI16Type(), b.lshr(ptr, shift));
  return {selector, b.trunc(b.getIntegerType(width), ptr)};
}

Instruction *X86::Lifter::liftFarTransfer() {
  auto [selector, offset] = readFarPointer();
  UnitAttr real = inst.arch->isRealMode() ? b.getUnitAttr() : UnitAttr();
  if (inst.getIClass() == XED_ICLASS_CALL_FAR)
    return b.create<x86::FarCall>(selector, offset, real);
  return b.create<x86::FarJump>(selector, offset, real);
}

/// A far load, segment POP or LKGS can change several locations. Resolve
/// the descriptor before any write, even when the effective address uses
/// the same segment or general register being loaded.
Instruction *X86::Lifter::liftSegmentTransfer() {
  const X86 &arch = *inst.arch;
  Value segment = operands.segment;
  Value base = operands.segmentBase;
  Value sp = arch.getStackPointer();
  SmallVector<Value, 3> dests, values;
  auto assign = [&](Value dest, Value value) {
    dests.push_back(dest);
    values.push_back(value);
  };
  Value selector;
  switch (inst.getIClass()) {
  case XED_ICLASS_PUSH:
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      Value word = readOperand(0);
      if (operands.stackType != word.getType())
        word = b.zext(operands.stackType, word);
      push(word);
    });
  case XED_ICLASS_POP: {
    Value offset = b.load(sp);
    selector = b.load(getStackSlot(offset));
    if (selector.getType() != b.getI16Type())
      selector = b.trunc(b.getI16Type(), selector);
    assign(sp, b.add(offset, operands.stackType.getWidth() / 8));
    break;
  }
  case XED_ICLASS_MOV: {
    Value dest = getStorage(operands.outputs.front());
    selector = readOperand(0);
    if (dest != segment) {
      Type type = getElementTypeOrSelf(dest.getType());
      if (type != selector.getType())
        selector = b.zext(type, selector);
      return b.store(dest, selector);
    }
    break;
  }
  case XED_ICLASS_LKGS:
    // LKGS replaces the inactive base and leaves the active GS base alone.
    segment = arch.gs;
    base = b.create<x86::MSR>(RefType::get(b.getI64Type()),
                              b.constant(b.getI32Type(), 0xc0000102));
    selector = readOperand(0);
    break;
  case XED_ICLASS_LDS:
  case XED_ICLASS_LES:
  case XED_ICLASS_LFS:
  case XED_ICLASS_LGS:
  case XED_ICLASS_LSS: {
    Value offset;
    std::tie(selector, offset) = readFarPointer();
    assign(getStorage(operands.outputs.front()), offset);
    break;
  }
  default:
    llvm_unreachable("unexpected segment transfer");
  }
  Value address;
  if (arch.isRealMode()) {
    address =
        b.shl(b.zext(b.getI32Type(), selector), b.constant(b.getI32Type(), 4));
  } else {
    auto resolved = b.create<x86::ResolveSegment>(
        b.getI16Type(), b.getI32Type(), selector, getPrivilegeLevel(),
        segment == arch.ss ? b.getUnitAttr() : UnitAttr(),
        arch.is64Bit() ? b.getUnitAttr() : UnitAttr());
    selector = resolved.getChecked();
    address = resolved.getBase();
  }
  assign(segment, selector);
  if (base) {
    Type type = getElementTypeOrSelf(base.getType());
    if (address.getType() != type)
      address = b.zext(type, address);
    assign(base, address);
  }
  Instruction *result;
  if (dests.size() == 1)
    result = b.store(segment, selector);
  else
    result = b.parallelStore(dests, values);
  if (segment == arch.ss)
    result->setAttr("x86.interrupt_shadow", b.getAttr<x86::StackShadowAttr>());
  return result;
}

Instruction *X86::Lifter::liftReturn() {
  Attribute linkage;
  switch (inst.getIClass()) {
  case XED_ICLASS_SYSRET:
  case XED_ICLASS_SYSRET_AMD:
  case XED_ICLASS_SYSRET64:
    linkage = b.getAttr<x86::SysretAttr>(
        inst.getIClass() == XED_ICLASS_SYSRET64 ? 64 : 32);
    break;
  case XED_ICLASS_SYSEXIT:
    linkage = b.getAttr<x86::SysexitAttr>(
        operands.stackType.getWidth() == 64 ? 64 : 32);
    break;
  case XED_ICLASS_RET_FAR: {
    uint16_t bytes = 0;
    if (!operands.inputs.empty())
      bytes = std::get<IntegerAttr>(operands.inputs.front())
                  .getValue()
                  .getZExtValue();
    linkage =
        b.getAttr<x86::FarReturnAttr>(operands.stackType.getWidth(), bytes);
    break;
  }
  case XED_ICLASS_IRET:
  case XED_ICLASS_IRETD:
  case XED_ICLASS_IRETQ:
    linkage =
        b.getAttr<x86::InterruptReturnAttr>(operands.stackType.getWidth());
    break;
  case XED_ICLASS_ERETS:
    linkage = b.getAttr<x86::SupervisorEventReturnAttr>();
    break;
  case XED_ICLASS_ERETU:
    linkage = b.getAttr<x86::UserEventReturnAttr>();
    break;
  case XED_ICLASS_RSM:
    linkage = b.getAttr<x86::ResumeFromSMMAttr>();
    break;
  case XED_ICLASS_UIRET:
    linkage = b.getAttr<x86::UserInterruptReturnAttr>();
    break;
  default:
    llvm_unreachable("unexpected return linkage");
  }
  auto ret = b.ret();
  ret->setAttr("x86.linkage", linkage);
  return ret;
}

/// On a failed selector check even the high half of a 32-bit register
/// destination survives. A select followed by an unconditional store would
/// clear it, and would also write to memory when ARPL makes no adjustment.
Instruction *X86::Lifter::writeIfZeroFlag(Value condition, Value value) {
  Value flags = inst.arch->rflags;
  auto effects = b.getAttr<x86::ZeroBitAttr>();
  int64_t bit = 1LL << x86::ZFAttr::getBitPosition();
  return b.create<scf::If>(
      condition,
      [&](OpBuilder &, Location) {
        Value set =
            b.bitOr(b.load(flags), b.constant(flags.getType(), bit), effects);
        b.parallelStore({getStorage(operands.outputs.front()), flags},
                        {value, set});
      },
      [&](OpBuilder &, Location) {
        b.store(flags, b.bitAnd(b.load(flags),
                                b.constant(flags.getType(), ~bit), effects));
      });
}

Instruction *X86::Lifter::liftAdjustPrivilege() {
  Value dest = readOperand(0);
  Value rpl = b.trunc(b.getI2Type(), readOperand(1));
  Value adjust = b.ult(b.trunc(b.getI2Type(), dest), rpl);
  Value index = b.bitAnd(dest, b.constant(b.getI16Type(), -4));
  return writeIfZeroFlag(adjust, b.bitOr(index, b.zext(b.getI16Type(), rpl)));
}

/// Index the accepted types by S:TYPE. Entries 0..15 are system
/// descriptors, 16..23 data and 24..31 code. The accessed bit is immaterial.
static uint32_t getDescriptorTypes(xed_iclass_enum_t kind, bool ia32e) {
  constexpr uint32_t segments = 0xffff0000;
  constexpr uint32_t ldt = 1 << 2;
  constexpr uint32_t taskState = (1 << 9) | (1 << 11);
  constexpr uint32_t taskState16 = (1 << 1) | (1 << 3);
  constexpr uint32_t callGate = 1 << 12;
  constexpr uint32_t legacyGates = (1 << 4) | (1 << 5);
  switch (kind) {
  case XED_ICLASS_VERR:
    // All data segments and readable code.
    return 0xccff0000;
  case XED_ICLASS_VERW:
    return 0x00cc0000;
  case XED_ICLASS_LAR:
    return segments | ldt | taskState | callGate |
           (ia32e ? 0 : taskState16 | legacyGates);
  case XED_ICLASS_LSL:
    return segments | ldt | taskState | (ia32e ? 0 : taskState16);
  default:
    llvm_unreachable("unexpected descriptor query");
  }
}

Instruction *X86::Lifter::liftDescriptorQuery() {
  // LSL also lists the old destination, which survives a failed lookup.
  Value selector = readOperand(operands.inputs.size() - 1);
  if (selector.getType() != b.getI16Type())
    selector = b.trunc(b.getI16Type(), selector);
  bool ia32e = inst.arch->isIA32e();
  auto query = b.create<x86::QueryDescriptor>(
      b.getI64Type(), b.getI1Type(), selector, getPrivilegeLevel(),
      ia32e ? b.getUnitAttr() : UnitAttr());
  Value entry = query.getDescriptor();
  auto type = b.getI32Type();
  Value high = b.trunc(type, b.lshr(entry, b.constant(b.getI64Type(), 32)));
  Value kind =
      b.bitAnd(b.lshr(high, b.constant(type, 8)), b.constant(type, 31));
  Value types = b.constant(type, getDescriptorTypes(inst.getIClass(), ia32e));
  Value accepted = b.trunc(b.getI1Type(), b.lshr(types, kind));
  Value success = b.bitAnd(query.getVisible(), accepted);
  if (operands.outputs.empty()) {
    Value flags = inst.arch->rflags;
    Type word = flags.getType();
    unsigned shift = x86::ZFAttr::getBitPosition();
    Value other = b.bitAnd(b.load(flags), b.constant(word, ~(1LL << shift)));
    Value bit = b.shl(b.zext(word, success), b.constant(word, shift));
    return b.store(flags, b.bitOr(other, bit, b.getAttr<x86::ZeroBitAttr>()));
  }

  Value result;
  if (inst.getIClass() == XED_ICLASS_LSL) {
    // Limit[19:16] already occupies the right position in the high dword.
    Value low = b.zext(type, b.trunc(b.getI16Type(), entry));
    Value limit = b.bitOr(low, b.bitAnd(high, b.constant(type, 0xf0000)));
    Value pages = b.trunc(b.getI1Type(), b.lshr(high, b.constant(type, 23)));
    Value scaled =
        b.bitOr(b.shl(limit, b.constant(type, 12)), b.constant(type, 4095));
    result = b.select(pages, scaled, limit);
  } else {
    // Choose zero for the undefined bits at 19:16.
    result = b.bitAnd(high, b.constant(type, 0xf0ff00));
  }
  Type dest = getStorage(operands.outputs.front()).getType();
  if (dest == b.getI16Type())
    result = b.trunc(dest, result);
  else if (dest == b.getI64Type())
    result = b.zext(dest, result);
  return writeIfZeroFlag(success, result);
}

Instruction *X86::Lifter::liftSystemDescriptor() {
  const X86 &arch = *inst.arch;
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardTransfer(privileged, [&] {
    Value selector = readOperand(0);
    Value table = b.load(arch.gdtr);
    Value reg = getStorage(operands.outputs.front());
    bool task = reg == arch.tr;
    Value cache = task ? arch.taskDescriptor : arch.ldtDescriptor;
    Value entry;
    if (task)
      entry = b.create<x86::AcquireTask>(cache.getType(), table, selector);
    else
      entry = b.create<x86::ResolveLDT>(cache.getType(), table, selector);
    b.parallelStore({reg, cache}, {selector, entry});
  });
}

/// Expose the service entry as an ordinary indirect call. X86 linkage
/// records how to enter the kernel and where the continuation lives.
Instruction *X86::Lifter::liftSystemCall() {
  const X86 &arch = *inst.arch;
  constexpr uint32_t sysenterEIP = 0x176;
  constexpr uint32_t star = 0xc0000081, lstar = 0xc0000082, cstar = 0xc0000083;
  bool sysenter = inst.getIClass() == XED_ICLASS_SYSENTER;
  uint32_t index = sysenterEIP;
  if (!sysenter)
    index = !arch.isIA32e() ? star : arch.is64Bit() ? lstar : cstar;
  auto ref = b.create<x86::MSR>(RefType::get(b.getI64Type()),
                                b.constant(b.getI32Type(), index));
  Value address = b.load(ref);
  if (!arch.isIA32e())
    address = b.trunc(b.getI32Type(), address);
  auto call = b.call(address);
  if (sysenter)
    call->setAttr("x86.linkage", b.getAttr<x86::SysenterAttr>());
  else
    call->setAttr("x86.linkage", b.getAttr<x86::SyscallAttr>());
  return call;
}

Instruction *X86::Lifter::liftMonitor() {
  const X86 &arch = *inst.arch;
  auto kind = inst.getIClass();
  if (kind == XED_ICLASS_MWAIT || kind == XED_ICLASS_MWAITX) {
    Value timeout;
    if (kind == XED_ICLASS_MWAITX)
      timeout = b.load(arch.ebx);
    return b.create<x86::MonitorWait>(b.load(arch.eax), b.load(arch.ecx),
                                      timeout);
  }
  Value address = operands.memory.getAddress(b, arch.getLinearAddressType());
  if (kind == XED_ICLASS_UMONITOR)
    return b.create<x86::UserMonitor>(address);
  UnitAttr extended;
  if (kind == XED_ICLASS_MONITORX)
    extended = b.getUnitAttr();
  return b.create<x86::Monitor>(address, b.load(arch.ecx), b.load(arch.edx),
                                extended);
}

Instruction *X86::Lifter::liftTimedWait() {
  const X86 &arch = *inst.arch;
  Value control = readOperand(0);
  // Only bit zero selects a wait state. Reserved bits fault before the
  // deadline is observed or any arithmetic flag changes.
  return guardTransfer(b.ult(control, b.constant(b.getI32Type(), 2)), [&] {
    Value deadline = join(b.load(arch.edx), b.load(arch.eax));
    UnitAttr monitored;
    if (inst.getIClass() == XED_ICLASS_UMWAIT)
      monitored = b.getUnitAttr();
    Value expired = b.create<x86::TimedWait>(
        b.getI1Type(), b.trunc(b.getI1Type(), control), deadline, monitored);
    // CF reports expiration of the OS deadline. The other five flags clear.
    Value bits = b.zext(arch.rflags.getType(), expired);
    b.store(arch.rflags, mergeArithmeticFlags(bits));
  });
}

/// User code has a separate CET control register. Rings 0 through 2
/// share the supervisor register.
Value X86::Lifter::getCETControl() {
  Value user = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 3));
  Value index = b.select(user, b.constant(b.getI32Type(), 0x6a0),
                         b.constant(b.getI32Type(), 0x6a2));
  return b.create<x86::MSR>(RefType::get(b.getI64Type()), index);
}

Value X86::Lifter::isCETEnabled() {
  Value cr4 = b.load(inst.arch->cr4);
  return b.trunc(b.getI1Type(), b.lshr(cr4, b.constant(cr4.getType(), 23)));
}

Value X86::Lifter::isCETEnabled(Value control, uint64_t mask) {
  Value bits = b.constant(b.getI64Type(), mask);
  return b.bitAnd(isCETEnabled(), b.eq(b.bitAnd(b.load(control), bits), bits));
}

/// ENDBR and RDSSP are NOPs when the corresponding CET facility is
/// disabled. The wrong ENDBR width also leaves the tracker unchanged.
Instruction *X86::Lifter::liftCETRead() {
  auto kind = inst.getIClass();
  bool endBranch = kind == XED_ICLASS_ENDBR32 || kind == XED_ICLASS_ENDBR64;
  if (inst.arch->isRealMode() ||
      (endBranch && (kind == XED_ICLASS_ENDBR64) != inst.arch->is64Bit()))
    return b.nop();
  Value control = getCETControl();
  constexpr unsigned shadowStack = 1, trackBranches = 4;
  Value enabled =
      isCETEnabled(control, endBranch ? trackBranches : shadowStack);
  return b.create<scf::If>(enabled, [&](OpBuilder &, Location) {
    if (endBranch) {
      // Return the tracker to IDLE and clear SUPPRESS.
      b.store(control,
              b.bitAnd(b.load(control), b.constant(b.getI64Type(), ~0xc00)));
      return;
    }
    Value pointer = b.load(inst.arch->ssp);
    if (kind == XED_ICLASS_RDSSPD)
      pointer = b.trunc(b.getI32Type(), pointer);
    writeOperand(0, pointer);
  });
}

/// A disabled feature raises #UD before accessing instruction operands.
Instruction *X86::Lifter::guardFeature(Value enabled,
                                       llvm::function_ref<void()> transfer) {
  return b.create<scf::If>(
      enabled, [&](OpBuilder &, Location) { transfer(); },
      [&](OpBuilder &, Location) { b.trap(b.constant(b.getI8Type(), 6)); });
}

Instruction *X86::Lifter::liftIncSSP() {
  return guardFeature(isCETEnabled(getCETControl(), 1), [&] {
    Value count = readOperand(0);
    auto slot = cast<IntegerType>(count.getType());
    unsigned bytes = slot.getWidth() / 8;
    Value old = b.load(inst.arch->ssp);
    Value n = b.trunc(b.getI8Type(), count);
    Value next = b.add(old, b.mul(b.zext(b.getI64Type(), n), bytes));
    auto probe = [&](Value address) { b.load(getShadowSlot(slot, address)); };
    // The first access is required even for a count of zero. For a
    // nonempty range both endpoints must succeed before SSP changes.
    probe(old);
    b.create<scf::If>(
        b.ult(b.constant(b.getI8Type(), 0), n),
        [&](OpBuilder &, Location) { probe(b.sub(next, bytes)); });
    b.store(inst.arch->ssp, next);
  });
}

Instruction *X86::Lifter::liftShadowStore(bool user) {
  // WRSS requires both SH_STK_EN and WR_SHSTK_EN. WRUSS instead
  // checks CR4.CET and CPL before using user-mode access rights.
  Value enabled = user ? isCETEnabled() : isCETEnabled(getCETControl(), 3);
  return guardFeature(enabled, [&] {
    Value ref = getStorage(operands.outputs.front());
    Value address = ref.getOwner<Deref>().getAddress();
    Value data = readOperand(0);
    unsigned width = cast<IntegerType>(data.getType()).getWidth();
    Type low = b.getIntegerType(width == 64 ? 3 : 2);
    Value valid = b.eq(b.trunc(low, address), b.constant(low, 0));
    if (user)
      valid = b.bitAnd(valid,
                       b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0)));
    guardTransfer(valid, [&] {
      if (user)
        ref.getOwner()->setAttr("x86.access",
                                b.getAttr<x86::UserShadowStackAttr>());
      else
        ref.getOwner()->setAttr("x86.access",
                                b.getAttr<x86::ShadowStackAttr>());
      b.store(ref, data);
    });
  });
}

Value X86::Lifter::getShadowSlot(Type type, Value address) {
  auto slot = b.deref(type, address);
  slot->setAttr("x86.access", b.getAttr<x86::ShadowStackAttr>());
  return slot;
}

/// Tokens always carry 64-bit addresses, including in legacy mode.
Value X86::Lifter::getShadowAddress() {
  Value address =
      operands.memory.getAddress(b, inst.arch->getLinearAddressType());
  if (address.getType() != b.getI64Type())
    address = b.zext(b.getI64Type(), address);
  return address;
}

Value X86::Lifter::isShadowAligned(Value address) {
  Type low = b.getIntegerType(3);
  return b.eq(b.trunc(low, address), b.constant(low, 0));
}

/// A busy token contains its own address with bit zero set. Setting an
/// invalid token raises #CP. Clearing one reports the failure through CF
/// and clears SSP regardless of the comparison outcome.
Instruction *X86::Lifter::liftShadowBusy(bool set) {
  auto msr = [&](unsigned index) -> Value {
    return b.create<x86::MSR>(RefType::get(b.getI64Type()),
                              b.constant(b.getI32Type(), index));
  };
  Value enabled = isCETEnabled(msr(0x6a2), 1);
  return guardFeature(enabled, [&] {
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    Value address = set ? Value(b.load(msr(0x6a4))) : getShadowAddress();
    guardTransfer(b.bitAnd(privileged, isShadowAligned(address)), [&] {
      Value slot = getShadowSlot(b.getI64Type(), address);
      Value token = b.load(slot);
      Value busy = b.bitOr(address, b.constant(b.getI64Type(), 1));
      Value valid = b.eq(token, set ? address : busy);
      Value ssp = inst.arch->ssp;
      Instruction *update;
      if (set) {
        update = b.create<scf::If>(
            valid,
            [&](OpBuilder &, Location) {
              b.parallelStore({slot, ssp}, {busy, address});
            },
            [&](OpBuilder &, Location) {
              b.store(slot, token);
              b.trap(b.constant(b.getI8Type(), 21));
            });
      } else {
        Value invalid = b.bitXor(valid, b.constant(b.getI1Type(), 1));
        Value flags = mergeArithmeticFlags(b.zext(b.getI64Type(), invalid));
        update = b.parallelStore({slot, ssp, inst.arch->rflags},
                                 {b.select(valid, address, token),
                                  b.constant(b.getI64Type(), 0), flags});
      }
      update->setAttr("x86.ordering", b.getAttr<x86::LockedAttr>());
    });
  });
}

/// Exchange a restore token for the previous SSP under a single lock.
/// Bit zero identifies the execution mode, bit one distinguishes the
/// two token kinds and bit two records a four-byte alignment hole.
Instruction *X86::Lifter::liftRestoreSSP() {
  const X86 &arch = *inst.arch;
  return guardFeature(isCETEnabled(getCETControl(), 1), [&] {
    Value address = getShadowAddress();
    guardTransfer(isShadowAligned(address), [&] {
      auto word = b.getI64Type();
      Value slot = getShadowSlot(word, address);
      Value token = b.load(slot);
      Value tag = b.trunc(b.getI2Type(), token);
      Value valid = b.eq(tag, b.constant(b.getI2Type(), arch.is64Bit()));
      if (!arch.is64Bit())
        valid = b.bitAnd(valid, b.ult(token, b.constant(word, 1LL << 32)));
      Value base = b.bitAnd(b.sub(token, 8), b.constant(word, -8));
      valid = b.bitAnd(valid, b.eq(base, address));
      auto update = b.create<scf::If>(
          valid,
          [&](OpBuilder &, Location) {
            Value previous =
                b.bitOr(b.load(arch.ssp), b.constant(word, 2 | arch.is64Bit()));
            Value hole = b.bitAnd(b.lshr(token, b.constant(word, 2)),
                                  b.constant(word, 1));
            b.parallelStore({slot, arch.ssp, arch.rflags},
                            {previous, address, mergeArithmeticFlags(hole)});
          },
          [&](OpBuilder &, Location) {
            b.store(slot, token);
            b.trap(b.constant(b.getI8Type(), 21));
          });
      update->setAttr("x86.ordering", b.getAttr<x86::LockedAttr>());
    });
  });
}

/// Pop the token left by RSTORSSP and write a restore token to the
/// previous stack. Only legacy and compatibility stacks can have a
/// four-byte alignment hole between the token and the next frame.
FailureOr<Instruction *> X86::Lifter::liftSavePrevSSP() {
  const X86 &arch = *inst.arch;
  auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
  if (failed(carry))
    return b.emitError("missing carry flag for SAVEPREVSSP");
  return guardFeature(isCETEnabled(getCETControl(), 1), [&] {
    Value current = b.load(arch.ssp);
    guardTransfer(isShadowAligned(current), [&] {
      auto word = b.getI64Type();
      Value token = b.load(getShadowSlot(word, current));
      Value valid =
          b.eq(b.bitAnd(token, b.constant(word, 2)), b.constant(word, 2));
      if (!arch.is64Bit())
        valid = b.bitAnd(valid, b.ult(token, b.constant(word, 1LL << 32)));
      auto save = [&](unsigned popped) {
        guardTransfer(valid, [&] {
          Value old = b.bitAnd(token, b.constant(word, -4));
          Value base = b.bitAnd(old, b.constant(word, -8));
          Value restore = b.bitOr(old, b.constant(word, arch.is64Bit()));
          // Write the padding first. If old is already aligned, the
          // eight-byte token overwrites these four bytes.
          Value padding = getShadowSlot(b.getI32Type(), b.sub(old, 4));
          Value slot = getShadowSlot(word, b.sub(base, 8));
          b.parallelStore(
              {padding, slot, arch.ssp},
              {b.constant(b.getI32Type(), 0), restore, b.add(current, popped)});
        });
      };
      b.create<scf::If>(
          *carry,
          [&](OpBuilder &, Location) {
            if (arch.is64Bit()) {
              b.trap(b.constant(b.getI8Type(), 13));
              return;
            }
            Value hole =
                b.load(getShadowSlot(b.getI32Type(), b.add(current, 8)));
            guardTransfer(b.eq(hole, b.constant(b.getI32Type(), 0)),
                          [&] { save(12); });
          },
          [&](OpBuilder &, Location) { save(8); });
    });
  });
}

/// Bounds registers always contain two 64-bit fields. Non-64-bit
/// memory forms transfer the low dword of each field consecutively.
Value X86::Lifter::convertBounds(Value bounds, bool toMemory) {
  if (inst.arch->is64Bit())
    return bounds;
  auto full = b.getVectorType({2}, b.getI64Type());
  auto packed = b.getVectorType({2}, b.getI32Type());
  if (toMemory)
    return b.bitcast(b.getI64Type(), b.trunc(packed, b.bitcast(full, bounds)));
  return b.bitcast(b.getIntegerType(128),
                   b.zext(full, b.bitcast(packed, bounds)));
}

Instruction *X86::Lifter::liftBoundMove() {
  const auto &mem = operands.memory;
  if (inst.getIClass() == XED_ICLASS_BNDMOV) {
    Value value = readOperand(0);
    if (mem.elementType)
      value = convertBounds(
          value, isa<Operands::MemoryOperand *>(operands.outputs.front()));
    return writeOperand(0, value);
  }

  // BNDMK takes the lower bound from the base alone. The upper bound
  // is the complement of the full effective address, without a load.
  auto type = inst.arch->getLinearAddressType();
  Value lower =
      mem.base ? b.load(mem.base).getResult() : b.constant(type, 0).getResult();
  if (lower.getType() != type)
    lower = b.zext(type, lower);
  Value upper = b.bitXor(mem.getAddress(b, type), b.constant(type, -1));
  return writeOperand(0, convertBounds(join(upper, lower), /*toMemory=*/false));
}

Instruction *X86::Lifter::liftBoundCheck() {
  auto type = inst.arch->getLinearAddressType();
  Value bounds = readOperand(0);
  Value address = operands.memory.offsetType
                      ? operands.memory.getAddress(b, type)
                      : readOperand(1);
  Value outside;
  if (inst.getIClass() == XED_ICLASS_BNDCL) {
    outside = b.ult(address, b.trunc(type, bounds));
  } else {
    Value high = b.lshr(bounds, b.constant(bounds.getType(), 64));
    Value upper = b.trunc(type, high);
    if (inst.getIClass() == XED_ICLASS_BNDCU)
      upper = b.bitXor(upper, b.constant(type, -1));
    outside = b.ult(upper, address);
  }
  return b.create<scf::If>(outside, [&](OpBuilder &, Location) {
    b.store(inst.arch->bndstatus, b.constant(b.getI64Type(), 1));
    b.trap(b.constant(b.getI8Type(), 5));
  });
}

Instruction *X86::Lifter::liftBoundTable() {
  const X86 &arch = *inst.arch;
  const bool wide = arch.is64Bit();
  auto type = arch.getLinearAddressType();
  unsigned bytes = type.getWidth() / 8;

  // A MIB names a pointer slot and the value of the pointer separately.
  // The index is the value to match, independent of the SIB scale.
  auto mem = operands.memory;
  Value pointer = mem.index ? b.load(mem.index).getResult()
                            : b.constant(type, 0).getResult();
  if (pointer.getType() != type)
    pointer = b.zext(type, pointer);
  mem.index = {};
  Value address =
      mem.base ? mem.getAddress(b, type) : b.constant(type, 0).getResult();

  Value user = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 3));
  Value supervisor = b.create<x86::MSR>(RefType::get(b.getI64Type()),
                                        b.constant(b.getI32Type(), 0xd90));
  Value config = b.select(user, b.load(arch.bndcfgu), b.load(supervisor));
  if (wide) {
    auto mask = [&](unsigned width) {
      return b.constant(type, llvm::maskTrailingOnes<uint64_t>(width));
    };
    Value bits = mask(48);
    if (arch.getUserBoundsAddressWidth() > 48)
      bits = b.select(user, mask(arch.getUserBoundsAddressWidth()), bits);
    address = b.bitAnd(address, bits);
  } else {
    config = b.trunc(type, config);
  }

  // Each directory entry points to a table spanning 1 MiB (4 KiB
  // outside 64-bit mode). Its low bit marks the table present.
  Value page = b.lshr(address, b.constant(type, wide ? 20 : 12));
  Value entry =
      b.add(b.bitAnd(config, b.constant(type, -4096)), b.mul(page, bytes));
  Value table = b.load(b.deref(type, entry));
  return b.create<scf::If>(
      b.trunc(b.getI1Type(), table),
      [&](OpBuilder &, Location) {
        Value base = b.bitAnd(table, b.constant(type, -int64_t(bytes)));
        Value offset =
            b.bitAnd(address, b.constant(type, wide ? 0xffff8 : 0xffc));
        Value row = b.add(base, b.mul(offset, 4));
        auto boundType = b.getIntegerType(2 * type.getWidth());
        Value bounds = b.deref(boundType, row);
        Value tag = b.deref(type, b.add(row, 2 * bytes));
        if (inst.getIClass() == XED_ICLASS_BNDSTX) {
          b.parallelStore({tag, bounds},
                          {pointer, convertBounds(readOperand(0), true)});
          return;
        }
        // A stale association yields INIT bounds, not a bounds fault.
        Value pair = b.select(b.eq(b.load(tag), pointer), b.load(bounds),
                              b.constant(boundType, 0));
        writeOperand(0, convertBounds(pair, false));
      },
      [&](OpBuilder &, Location) {
        Value status = wide ? entry : Value(b.zext(b.getI64Type(), entry));
        b.store(arch.bndstatus, b.bitOr(status, b.constant(b.getI64Type(), 2)));
        b.trap(b.constant(b.getI8Type(), 5));
      });
}

/// Check the sign extension of a linear address at the active paging depth.
Value X86::Lifter::isCanonicalAddress(Value address) {
  Value cr4 = b.load(inst.arch->cr4);
  Value la57 =
      b.trunc(b.getI1Type(), b.lshr(cr4, b.constant(cr4.getType(), 12)));
  auto extend = [&](unsigned width) {
    return b.sext(b.getI64Type(), b.trunc(b.getIntegerType(width), address));
  };
  return b.eq(address, b.select(la57, extend(57), extend(48)));
}

void X86::Lifter::invalidatePCID() {
  Value scope = readOperand(0);
  Value descriptor = readOperand(1);
  Value context = b.trunc(b.getI64Type(), descriptor);
  Value address = b.trunc(
      b.getI64Type(), b.lshr(descriptor, b.constant(descriptor.getType(), 64)));
  Value valid = b.bitAnd(b.ult(scope, b.constant(scope.getType(), 4)),
                         b.ult(context, b.constant(b.getI64Type(), 4096)));

  // Only a single-context request needs PCIDE for a nonzero PCID.
  Value allowed = b.eq(context, b.constant(b.getI64Type(), 0));
  if (inst.arch->is64Bit()) {
    Value cr4 = b.load(inst.arch->cr4);
    Value pcide =
        b.trunc(b.getI1Type(), b.lshr(cr4, b.constant(cr4.getType(), 17)));
    allowed = b.bitOr(allowed, pcide);
  }
  Value global = b.ult(b.constant(scope.getType(), 1), scope);
  valid = b.bitAnd(valid, b.bitOr(global, allowed));
  // Even the 32-bit encoding uses all 64 bits of the linear address.
  Value skipAddress = b.ult(b.constant(scope.getType(), 0), scope);
  valid = b.bitAnd(valid, b.bitOr(skipAddress, isCanonicalAddress(address)));
  guardTransfer(valid, [&] {
    b.create<x86::InvalidatePCID>(b.trunc(b.getI2Type(), scope),
                                  b.trunc(b.getIntegerType(12), context),
                                  address);
  });
}

Instruction *X86::Lifter::liftPageInvalidation() {
  const X86 &arch = *inst.arch;
  auto type = arch.getLinearAddressType();
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardTransfer(privileged, [&] {
    switch (inst.getIClass()) {
    case XED_ICLASS_INVPCID:
      invalidatePCID();
      break;
    case XED_ICLASS_INVLPG:
      b.create<x86::InvalidatePage>(operands.memory.getAddress(b, type),
                                    Value());
      break;
    case XED_ICLASS_INVLPGA: {
      Value address = readOperand(0);
      if (address.getType() != type)
        address = b.zext(type, address);
      b.create<x86::InvalidatePage>(address, readOperand(1));
      break;
    }
    case XED_ICLASS_INVLPGB:
      b.create<x86::BroadcastInvalidation>(readOperand(0), readOperand(1),
                                           readOperand(2));
      break;
    case XED_ICLASS_TLBSYNC:
      b.create<x86::TLBSync>(b.load(arch.is64Bit() ? arch.rax : arch.eax));
      break;
    default:
      llvm_unreachable("unexpected page invalidation");
    }
  });
}

Instruction *X86::Lifter::liftEnqueue() {
  const X86 &arch = *inst.arch;
  auto type = arch.getLinearAddressType();
  // The destination is always ES:reg, independent of source overrides.
  Operands::MemoryOperand port{};
  port.base = getInputStorage(0);
  port.offsetType = cast<IntegerType>(port.base.getType());
  port.segmentBase = arch.esbase;
  Value address = port.getAddress(b, type);
  Value aligned =
      b.eq(b.bitAnd(address, b.constant(type, 63)), b.constant(type, 0));

  bool supervisor = inst.getIClass() == XED_ICLASS_ENQCMDS;
  Value pasid, permitted;
  if (supervisor) {
    permitted = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  } else {
    pasid = loadMSR(0xd93);
    permitted =
        b.trunc(b.getI1Type(), b.lshr(pasid, b.constant(b.getI64Type(), 31)));
  }
  return guardTransfer(b.bitAnd(aligned, permitted), [&] {
    Value command = readOperand(1);
    Value header = b.trunc(b.getI32Type(), command);
    // The supervisor form supplies the privilege and process ID fields.
    // User commands must leave the entire header empty for the CPU.
    if (supervisor)
      header = b.bitAnd(header, b.constant(b.getI32Type(), 0x7ff00000));
    guardTransfer(b.eq(header, b.constant(b.getI32Type(), 0)), [&] {
      if (!supervisor) {
        Value id = b.trunc(b.getIntegerType(20), pasid);
        command = b.bitOr(command, b.zext(command.getType(), id));
      }
      Value destination = b.deref(command.getType(), address);
      Value retry = b.create<x86::Enqueue>(b.getI1Type(), destination, command);
      b.store(arch.rflags, getFailureFlags(retry));
    });
  });
}

Value X86::Lifter::loadMSR(uint32_t number) {
  Value index = b.constant(b.getI32Type(), number);
  return b.load(b.create<x86::MSR>(RefType::get(b.getI64Type()), index));
}

/// UITT and UPID accesses have supervisor privilege even when SENDUIPI
/// itself executes in user mode. Check each entry before following it.
Instruction *X86::Lifter::liftSendUserInterrupt() {
  auto word = b.getI64Type();
  Value table = loadMSR(0x98a);
  Value cr4 = b.load(inst.arch->cr4);
  Value enabled = b.trunc(b.getI1Type(),
                          b.bitAnd(table, b.lshr(cr4, b.constant(word, 25))));
  auto slot = [&](Value address) {
    auto ref = b.deref(b.getIntegerType(128), address);
    ref->setAttr("x86.access", b.getAttr<x86::SupervisorAccessAttr>());
    return ref.getResult();
  };
  return guardFeature(enabled, [&] {
    Value last = b.zext(word, b.trunc(b.getI32Type(), loadMSR(0x988)));
    Value index = readOperand(0);
    guardTransfer(b.ult(index, b.add(last, 1)), [&] {
      Value base = b.bitAnd(table, b.constant(word, -16));
      Value target = b.load(slot(b.add(base, b.mul(index, 16))));
      Value low = b.trunc(word, target);
      // Bit zero validates the entry. Only the six-bit vector at bit
      // eight and the 64-byte aligned descriptor address may be nonzero.
      Value valid = b.eq(b.bitAnd(low, b.constant(word, ~int64_t(0x3f00))),
                         b.constant(word, 1));
      Value address =
          b.trunc(word, b.lshr(target, b.constant(target.getType(), 64)));
      Value aligned =
          b.eq(b.bitAnd(address, b.constant(word, 63)), b.constant(word, 0));
      guardTransfer(b.bitAnd(valid, aligned),
                    [&] { postUserInterrupt(low, slot(address)); });
    });
  });
}

void X86::Lifter::postUserInterrupt(Value target, Value descriptor) {
  Value old = b.load(descriptor);
  auto word = b.getI64Type();
  Value control = b.trunc(word, old);
  Value reserved = b.bitAnd(control, b.constant(word, 0xff00fffc));
  Instruction *post = guardTransfer(b.eq(reserved, b.constant(word, 0)), [&] {
    Value uv =
        b.bitAnd(b.lshr(target, b.constant(word, 8)), b.constant(word, 63));
    Value shift = b.zext(old.getType(), b.add(uv, 64));
    Value pending = b.bitOr(old, b.shl(b.constant(old.getType(), 1), shift));

    // Make the decision from the old ON and SN bits. Setting ON before
    // this test would suppress the first notification as well.
    Value notify =
        b.eq(b.trunc(b.getI2Type(), control), b.constant(b.getI2Type(), 0));
    b.create<scf::If>(
        notify,
        [&](OpBuilder &, Location) {
          b.store(descriptor, b.bitOr(pending, b.constant(old.getType(), 1)));
          Value apic = loadMSR(0x1b);
          Value extended =
              b.trunc(b.getI1Type(), b.lshr(apic, b.constant(word, 10)));
          Value dest =
              b.trunc(b.getI32Type(), b.lshr(control, b.constant(word, 32)));
          Value legacy =
              b.trunc(b.getI8Type(), b.lshr(control, b.constant(word, 40)));
          Value id = b.select(extended, dest, b.zext(b.getI32Type(), legacy));
          Value vector =
              b.trunc(b.getI8Type(), b.lshr(control, b.constant(word, 16)));
          b.create<x86::NotifyProcessor>(id, vector);
        },
        [&](OpBuilder &, Location) { b.store(descriptor, pending); });
  });
  post->setAttr("x86.ordering", b.getAttr<x86::LockedAttr>());
}

Instruction *X86::Lifter::liftVMCSPointer() {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  Value current = b.load(arch.vmcs);
  if (inst.getIClass() == XED_ICLASS_VMPTRST) {
    // An invalid current pointer is a valid result of VMPTRST.
    Value dest = getStorage(operands.outputs.front());
    return b.parallelStore(
        {dest, arch.rflags},
        {current, mergeArithmeticFlags(b.constant(word, 0))});
  }
  auto status = b.getI2Type();
  Value next;
  switch (inst.getIClass()) {
  case XED_ICLASS_VMCLEAR:
    next = b.create<x86::ClearVMCS>(status, word, current, readOperand(0))
               .getNext();
    break;
  case XED_ICLASS_VMPTRLD:
    next = b.create<x86::LoadVMCS>(status, word, current, readOperand(0))
               .getNext();
    break;
  case XED_ICLASS_VMXON:
    next = b.create<x86::EnterVMX>(status, word, current, readOperand(0))
               .getNext();
    break;
  case XED_ICLASS_VMXOFF:
    next = b.create<x86::LeaveVMX>(status, word, current).getNext();
    break;
  default:
    llvm_unreachable("unexpected VMCS pointer operation");
  }
  return b.store(arch.vmcs, next);
}

Instruction *X86::Lifter::liftVMXInvalidation() {
  bool ept = inst.getIClass() == XED_ICLASS_INVEPT;
  Value kind = readOperand(0);
  Value scope = b.trunc(b.getI2Type(), kind);
  // IA32_VMX_EPT_VPID_CAP assigns one bit per supported scope,
  // starting at bit 24 for EPT and bit 40 for VPID. Check the full
  // register before using the two-bit selector to index the bitmap.
  Value caps = loadMSR(0x48c);
  Value field = b.lshr(caps, b.constant(b.getI64Type(), ept ? 24 : 40));
  Value mask = b.bitAnd(field, b.constant(b.getI64Type(), ept ? 6 : 15));
  Value selected = b.lshr(mask, b.zext(b.getI64Type(), scope));
  Value enabled = b.bitAnd(b.ult(kind, b.constant(kind.getType(), 4)),
                           b.trunc(b.getI1Type(), selected));
  Value current = b.load(inst.arch->vmcs);
  Value descriptor = getInputStorage(1);
  if (ept)
    return b.create<x86::InvalidateEPT>(b.getI2Type(), current, scope, enabled,
                                        descriptor);
  return b.create<x86::InvalidateVPID>(b.getI2Type(), current, scope, enabled,
                                       descriptor);
}

Value X86::Lifter::physicalSlot(Type type, Value address) {
  auto slot = b.deref(type, address);
  slot->setAttr("x86.access", b.getAttr<x86::PhysicalAttr>());
  return slot;
}

/// VMLOAD and VMSAVE transfer the state omitted by the VMRUN world
/// switch. The VMCB layout is fixed even for a 32-bit physical address.
FailureOr<Instruction *> X86::Lifter::liftVMCB() {
  const X86 &arch = *inst.arch;
  if (arch.getPhysicalAddressWidth() < 12 ||
      arch.getPhysicalAddressWidth() > 64)
    return b.emitError("invalid X86 physical address width");
  auto word = b.getI64Type();
  Value address = readOperand(0);
  if (address.getType() != word)
    address = b.zext(word, address);
  Value efer = loadMSR(0xc0000080);
  Value enabled = b.trunc(b.getI1Type(), b.lshr(efer, b.constant(word, 12)));
  return guardFeature(enabled, [&] {
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    uint64_t mask =
        llvm::maskTrailingOnes<uint64_t>(arch.getPhysicalAddressWidth());
    Value invalid = b.bitAnd(address, b.constant(word, ~mask | 4095));
    Value valid = b.eq(invalid, b.constant(word, 0));
    guardTransfer(b.bitAnd(privileged, valid), [&] {
      if (inst.getIClass() == XED_ICLASS_VMRUN) {
        Value guest = physicalSlot(b.getI8Type(), address);
        Value host = physicalSlot(b.getI8Type(), loadMSR(0xc0010117));
        Value next = b.constant(arch.getLinearAddressType(),
                                inst.loc.getOffset() + inst.loc.getLength());
        b.create<x86::RunGuest>(guest, host, next);
        return;
      }

      SmallVector<Value, 12> destinations, sources;
      auto transfer = [&](unsigned offset, Value state) {
        Type type = getElementTypeOrSelf(state.getType());
        Value slot = physicalSlot(type, b.add(address, offset));
        if (inst.getIClass() == XED_ICLASS_VMLOAD)
          std::swap(slot, state);
        destinations.push_back(slot);
        sources.push_back(b.load(state));
      };
      transfer(0x440, arch.fsState);
      transfer(0x450, arch.gsState);
      transfer(0x470, arch.ldtrState);
      transfer(0x490, arch.trState);

      // STAR, LSTAR, CSTAR, SFMASK, KERNEL_GS_BASE, SYSENTER_CS,
      // SYSENTER_ESP and SYSENTER_EIP occupy eight consecutive qwords.
      unsigned offset = 0x600;
      for (uint32_t index : {0xc0000081u, 0xc0000082u, 0xc0000083u, 0xc0000084u,
                             0xc0000102u, 0x174u, 0x175u, 0x176u}) {
        transfer(offset, b.create<x86::MSR>(RefType::get(word),
                                            b.constant(b.getI32Type(), index)));
        offset += 8;
      }
      b.parallelStore(destinations, sources);
    });
  });
}

Instruction *X86::Lifter::liftReverseMap() {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  auto code = b.getI32Type();
  // The host names a physical page. Guest instructions start with
  // a virtual address and ask the processor to check the translation.
  bool split = inst.getIClass() == XED_ICLASS_PSMASH;
  int64_t pageSize = split ? 0x200000 : 0x1000;
  Value address = readOperand(0);
  if (address.getType() != word)
    address = b.zext(word, address);
  Value page = b.bitAnd(address, b.constant(word, -pageSize));
  if (split) {
    auto op = b.create<x86::SplitPage>(code, word, page);
    return b.store(arch.eax, op.getCode());
  }
  if (inst.getIClass() == XED_ICLASS_RMPUPDATE) {
    Value entry = b.load(b.deref(b.getIntegerType(128), readOperand(1)));
    auto op = b.create<x86::UpdatePage>(code, word, page, entry);
    return b.store(arch.eax, op.getCode());
  }
  Value large = b.trunc(b.getI1Type(), readOperand(1));
  Value control = readOperand(2);
  if (inst.getIClass() == XED_ICLASS_PVALIDATE) {
    Value validate = b.trunc(b.getI1Type(), control);
    auto op = b.create<x86::ValidatePage>(code, word, page, large, validate);
    return b.store(arch.eax, op.getCode());
  }
  Value vmpl = b.trunc(b.getI8Type(), control);
  Value permissions =
      b.trunc(b.getI8Type(), b.lshr(control, b.constant(word, 8)));
  Value vmsa = b.trunc(b.getI1Type(), b.lshr(control, b.constant(word, 16)));
  auto op = b.create<x86::AdjustPage>(code, word, page, large, vmpl,
                                      permissions, vmsa);
  return b.store(arch.eax, op.getCode());
}

void X86::Lifter::writePlatformStatus(Value code) {
  const X86 &arch = *inst.arch;
  Value dest = arch.is64Bit() ? arch.rax : arch.eax;
  b.store(dest, code);
  Value failed = b.ult(b.constant(code.getType(), 0), b.load(dest));
  b.store(arch.rflags, getFailureFlags(failed));
}

Instruction *X86::Lifter::liftBindKey() {
  const X86 &arch = *inst.arch;
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardFeature(privileged, [&] {
    Value src = b.load(arch.rbx);
    Value dst = b.load(arch.rcx);
    auto word = b.getI64Type();
    Value valid = b.bitAnd(isCanonicalAddress(src), isCanonicalAddress(dst));
    Value low = b.bitAnd(b.bitOr(src, dst), b.constant(word, 255));
    valid = b.bitAnd(valid, b.eq(low, b.constant(word, 0)));
    valid = b.bitAnd(valid, b.eq(b.eq(src, dst), b.constant(b.getI1Type(), 0)));
    guardTransfer(valid, [&] {
      auto read = [&](unsigned offset, unsigned width) -> Value {
        return b.load(b.deref(b.getIntegerType(width), b.add(src, offset)));
      };
      auto zero = [&](Value v) { return b.eq(v, b.constant(v.getType(), 0)); };
      // Only bit zero of BTDATA[32] is defined. The 32-byte
      // challenge precedes it and the rest of BTDATA is reserved.
      Value control = read(160, 768);
      Value reserved = b.lshr(control, b.constant(control.getType(), 1));
      Value header = b.bitAnd(zero(read(16, 64)), zero(read(36, 224)));
      guardTransfer(b.bitAnd(header, zero(reserved)), [&] {
        Value output = b.deref(b.getIntegerType(2048), dst);
        writePlatformStatus(
            b.create<x86::BindKey>(word, read(64, 512), read(128, 256),
                                   b.trunc(b.getI1Type(), control), output));
      });
    });
  });
}

Instruction *X86::Lifter::liftPlatformConfig() {
  const X86 &arch = *inst.arch;
  auto word = b.getI32Type();
  auto wide = b.getI64Type();
  Value leaf = b.load(arch.eax);
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardFeature(privileged, [&] {
    auto program = [&] {
      Value address = b.load(arch.is64Bit() ? arch.rbx : arch.ebx);
      if (arch.dsbase)
        address = b.add(b.load(arch.dsbase), address);
      auto type = address.getType();
      Value low = b.bitAnd(address, b.constant(type, 255));
      Value aligned = b.eq(low, b.constant(type, 0));
      Value supported = b.ult(leaf, b.constant(word, arch.is64Bit() ? 2 : 1));
      guardTransfer(b.bitAnd(aligned, supported), [&] {
        Value id = b.load(b.deref(b.getI16Type(), address));
        Value control = b.load(b.deref(word, b.add(address, 2)));
        Value storage = b.trunc(b.getI1Type(), leaf);
        // Storage keys support only the direct and random commands.
        Value mask = b.select(storage, b.constant(word, 0xff0000fe),
                              b.constant(word, 0xff0000fc));
        Value valid = b.eq(b.bitAnd(control, mask), b.constant(word, 0));
        guardTransfer(valid, [&] {
          auto key = b.getIntegerType(512);
          Value command = b.trunc(b.getI2Type(), control);
          Value algorithm =
              b.trunc(b.getI16Type(), b.lshr(control, b.constant(word, 8)));
          Value data = b.load(b.deref(key, b.add(address, 64)));
          Value tweak = b.load(b.deref(key, b.add(address, 128)));
          Value status = b.create<x86::ProgramKey>(wide, storage, id, command,
                                                   algorithm, data, tweak);
          if (!arch.is64Bit())
            status = b.trunc(word, status);
          writePlatformStatus(status);
        });
      });
    };
    if (!arch.is64Bit())
      return program();

    // The wrapped-key leaf moves the control word into RBX and names
    // the bind structure through RCX instead of the usual RBX pointer.
    b.create<scf::If>(
        b.eq(leaf, b.constant(word, 2)),
        [&](OpBuilder &, Location) {
          Value control = b.load(arch.rbx);
          Value address = b.load(arch.rcx);
          Value reserved = b.bitAnd(control, b.constant(wide, 0xff0000));
          Value low = b.bitAnd(address, b.constant(wide, 255));
          guardTransfer(b.eq(b.bitOr(reserved, low), b.constant(wide, 0)), [&] {
            Value id = b.trunc(b.getI16Type(), control);
            Value algorithm =
                b.trunc(b.getI16Type(), b.lshr(control, b.constant(wide, 24)));
            Value bound = b.load(b.deref(b.getIntegerType(2048), address));
            writePlatformStatus(
                b.create<x86::ProgramBoundKey>(wide, id, algorithm, bound));
          });
        },
        [&](OpBuilder &, Location) { program(); });
  });
}

Instruction *X86::Lifter::liftSecureInit() {
  const X86 &arch = *inst.arch;
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardTransfer(privileged, [&] {
    auto word = b.getI32Type();
    auto half = b.getI16Type();
    Value zero = b.constant(word, 0);
    Value base = b.bitAnd(b.load(arch.eax), b.constant(word, 0xffff0000));
    // The low two words of the physical block hold the entry offset
    // and the number of bytes covered by the launch measurement.
    Value length = b.load(physicalSlot(half, b.add(base, 2)));
    b.create<x86::PrepareLoader>(physicalSlot(b.getI8Type(), base), length);
    auto id = b.create<x86::CPUID>(b.constant(word, 1), zero);
    b.parallelStore(
        {arch.eax, arch.esp, arch.edx, arch.ecx, arch.ebx, arch.ebp, arch.esi,
         arch.edi, arch.cs, arch.ss, arch.rflags, arch.gif},
        {base, b.add(base, 65536), id.getEax(), zero, zero, zero, zero, zero,
         b.constant(half, 8), b.constant(half, 16),
         b.constant(b.getI64Type(), 2), b.constant(b.getI1Type(), 0)});
    if (arch.is64Bit()) {
      Value cleared = b.constant(b.getI64Type(), 0);
      b.parallelStore({arch.r8, arch.r9, arch.r10, arch.r11, arch.r12, arch.r13,
                       arch.r14, arch.r15},
                      SmallVector<Value, 8>(8, cleared));
    }
    Value entry = b.load(physicalSlot(half, b.load(arch.eax)));
    b.jump(b.add(b.load(arch.eax), b.zext(word, entry)));
  });
}

Instruction *X86::Lifter::liftGetSec() {
  const X86 &arch = *inst.arch;
  Value cr4 = b.load(arch.cr4);
  Value smxe = b.lshr(cr4, b.constant(cr4.getType(), 14));
  return guardFeature(b.trunc(b.getI1Type(), smxe), [&] {
    auto dispatch = [&](int64_t leaf) {
      // CAPABILITIES is always available. Gate the other functions
      // before their privilege checks to distinguish #UD from #GP.
      if (leaf == 0)
        return liftSecureFunction(leaf);
      auto type = b.getI32Type();
      Value caps = b.create<x86::SMXCapabilities>(type, b.constant(type, 0));
      Value enabled =
          b.trunc(b.getI1Type(), b.lshr(caps, b.constant(type, leaf)));
      guardFeature(enabled, [&] {
        if (leaf == 6)
          return liftSecureFunction(leaf);
        Value privileged =
            b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
        guardTransfer(privileged, [&] { liftSecureFunction(leaf); });
      });
    };
    b.create<scf::IndexSwitch>(
        b.load(arch.eax), ArrayRef<int64_t>{0, 2, 3, 4, 5, 6, 7, 8}, dispatch,
        [&] { b.trap(b.constant(b.getI8Type(), 6)); });
  });
}

void X86::Lifter::liftSecureFunction(int64_t leaf) {
  const X86 &arch = *inst.arch;
  auto type = b.getI32Type();
  switch (leaf) {
  case 0:
    b.store(arch.eax, b.create<x86::SMXCapabilities>(type, b.load(arch.ebx)));
    break;
  case 2: {
    Value next = b.constant(arch.getLinearAddressType(),
                            inst.loc.getOffset() + inst.loc.getLength());
    b.create<x86::EnterAC>(physicalSlot(b.getI8Type(), b.load(arch.ebx)),
                           b.load(arch.ecx), next);
    break;
  }
  case 3:
    guardTransfer(b.eq(b.load(arch.edx), b.constant(type, 0)), [&] {
      b.create<x86::ExitAC>();
      b.jump(b.load(arch.is64Bit() ? arch.rbx : arch.ebx));
    });
    break;
  case 4:
    b.create<x86::MeasuredLaunch>(physicalSlot(b.getI8Type(), b.load(arch.ebx)),
                                  b.load(arch.ecx), b.load(arch.edx));
    break;
  case 5:
    b.create<x86::MeasuredExit>();
    break;
  case 6: {
    auto info =
        b.create<x86::SMXParameters>(type, type, type, b.load(arch.ebx));
    b.parallelStore({arch.eax, arch.ebx, arch.ecx},
                    {info.getEax(), info.getEbx(), info.getEcx()});
    break;
  }
  case 7:
    guardTransfer(b.eq(b.load(arch.ebx), b.constant(type, 0)),
                  [&] { b.create<x86::UnmaskSMI>(); });
    break;
  case 8:
    b.create<x86::WakeProcessors>();
    break;
  default:
    llvm_unreachable("unknown GETSEC leaf");
  }
}

Instruction *X86::Lifter::liftTDCall() {
  const X86 &arch = *inst.arch;
  return guardFeature(b.load(arch.vmx_nonroot), [&] {
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    guardTransfer(privileged, [&] {
      Value function = b.load(arch.is64Bit() ? arch.rax : arch.eax);
      Value argument = b.load(arch.is64Bit() ? arch.rcx : arch.ecx);
      b.create<x86::TDCall>(b.load(arch.vmcs), function, argument);
    });
  });
}

Instruction *X86::Lifter::guardSEAMRoot(llvm::function_ref<void()> body) {
  const X86 &arch = *inst.arch;
  Value root = b.eq(b.load(arch.vmx_nonroot), b.constant(b.getI1Type(), 0));
  return guardFeature(b.bitAnd(b.load(arch.seam), root), [&] {
    guardTransfer(b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0)),
                  body);
  });
}

Instruction *X86::Lifter::liftSEAMCall() {
  const X86 &arch = *inst.arch;
  Value zero = b.constant(b.getI1Type(), 0);
  Value outside = b.eq(b.bitOr(b.load(arch.smm), b.load(arch.seam)), zero);
  return guardFeature(b.bitAnd(b.load(arch.vmx), outside), [&] {
    Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
    guardTransfer(privileged, [&] {
      // A guest exits before the processor examines the SEAM range.
      b.create<scf::If>(
          b.load(arch.vmx_nonroot),
          [&](OpBuilder &, Location) {
            b.create<x86::InterceptSEAMCall>(b.load(arch.vmcs));
          },
          [&](OpBuilder &, Location) {
            Value mask = loadMSR(0x1401);
            Value valid = b.trunc(b.getI1Type(),
                                  b.lshr(mask, b.constant(b.getI64Type(), 11)));
            Value ready = b.eq(b.load(arch.mov_ss_shadow), zero);
            guardTransfer(b.bitAnd(valid, ready), [&] {
              b.create<x86::CallSEAM>(b.getI2Type(), b.load(arch.vmcs),
                                      b.load(arch.rax));
            });
          });
    });
  });
}

Instruction *X86::Lifter::liftSEAMOps() {
  const X86 &arch = *inst.arch;
  return guardSEAMRoot([&] {
    auto type = b.getI64Type();
    static constexpr int64_t functions[] = {0, 1, 2, 3,  4,  5, 6,
                                            7, 8, 9, 10, 11, 15};
    b.create<scf::IndexSwitch>(
        b.load(arch.rax), functions,
        [&](int64_t leaf) {
          if (!leaf)
            return liftSEAMFunction(leaf);
          Value mask = b.create<x86::SEAMCapabilities>(type);
          Value enabled =
              b.trunc(b.getI1Type(), b.lshr(mask, b.constant(type, leaf)));
          if (leaf == 2 || leaf == 3 || leaf == 10)
            enabled = b.bitAnd(enabled, b.load(arch.seam_loader));
          guardTransfer(enabled, [&] { liftSEAMFunction(leaf); });
        },
        [&] { b.trap(b.constant(b.getI8Type(), 13)); });
  });
}

void X86::Lifter::liftSEAMFunction(int64_t leaf) {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  auto aligned = [&](Value address, unsigned alignment) {
    return b.eq(b.bitAnd(address, b.constant(word, alignment - 1)),
                b.constant(word, 0));
  };
  switch (leaf) {
  case 0:
    b.store(arch.rax, b.create<x86::SEAMCapabilities>(word));
    break;
  case 1:
  case 5:
    createSEAMReport(leaf == 5);
    break;
  case 2:
    b.create<x86::ClearSEAMDatabase>();
    writePlatformStatus(b.constant(word, 0));
    break;
  case 3:
    writePlatformStatus(b.create<x86::InsertSEAMRecord>(word));
    break;
  case 4:
    getSEAMDatabaseReference();
    break;
  case 6: {
    Value address = b.load(arch.rbx);
    guardTransfer(aligned(address, 256), [&] {
      Value report = b.load(b.deref(b.getIntegerType(2048), address));
      writePlatformStatus(b.create<x86::VerifySEAMReport>(word, report));
    });
    break;
  }
  case 7:
    // Version zero contains twelve consecutive qwords.
    b.store(arch.rax, b.constant(word, 12 << 8));
    break;
  case 8:
  case 9:
    guardTransfer(aligned(b.load(arch.rcx), 8),
                  [&] { transferTDState(leaf == 9); });
    break;
  case 10:
    b.create<x86::UpdateReportKey>();
    break;
  case 11: {
    Value request = b.load(arch.rcx);
    Value key = b.load(arch.rdx);
    guardTransfer(b.bitAnd(aligned(request, 128), aligned(key, 32)), [&] {
      writePlatformStatus(b.create<x86::GetSEAMKey>(
          word, b.deref(b.getI8Type(), request), b.deref(b.getI8Type(), key)));
    });
    break;
  }
  case 15: {
    Value zero = b.constant(word, 0);
    Value features = b.create<x86::SEAMFeatures>(word);
    b.parallelStore({arch.rax, arch.rbx, arch.rcx, arch.rdx, arch.rflags},
                    {features, zero, zero, zero, mergeArithmeticFlags(zero)});
    break;
  }
  default:
    llvm_unreachable("unknown SEAMOPS leaf");
  }
}

void X86::Lifter::createSEAMReport(bool database) {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  Value dest = b.load(arch.rcx);
  Value data = b.load(arch.r8);
  Value hash = b.load(arch.r9);
  Value low = b.bitAnd(b.bitOr(data, hash), b.constant(word, 63));
  Value offset = b.bitAnd(dest, b.constant(word, 1023));
  guardTransfer(b.eq(b.bitOr(low, offset), b.constant(word, 0)), [&] {
    Value kind = b.load(arch.rdx);
    Value type = b.bitAnd(kind, b.constant(word, ~0xffff7fLL));
    // Invalid report types report SEAMERR_BAD_INPUT without touching
    // either source. Alignment faults have priority over this status.
    b.create<scf::If>(
        b.eq(type, b.constant(word, 128)),
        [&](OpBuilder &, Location) {
          Value report = b.deref(b.getI8Type(), dest);
          Value bytes = b.deref(b.getI8Type(), data);
          Value info = b.deref(b.getI8Type(), hash);
          if (!database)
            return writePlatformStatus(
                b.create<x86::SEAMReport>(word, report, kind, bytes, info));
          Value nonce = join(join(b.load(arch.r14), b.load(arch.r13)),
                             join(b.load(arch.r12), b.load(arch.r11)));
          writePlatformStatus(b.create<x86::SEAMDatabaseReport>(
              word, report, kind, bytes, info, b.load(arch.r10), nonce));
        },
        [&](OpBuilder &, Location) {
          writePlatformStatus(b.constant(word, 1));
        });
  });
}

void X86::Lifter::getSEAMDatabaseReference() {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  auto wide = b.getIntegerType(256);
  auto record = b.create<x86::SEAMDatabaseReference>(word, word, wide, word);
  Value ok = b.eq(record.getStatus(), b.constant(word, 0));
  SmallVector<Value> dests{arch.rax, arch.r15, arch.r10};
  SmallVector<Value> values{record.getStatus(), record.getCapacity(),
                            b.select(ok, record.getIndex(), b.load(arch.r10))};
  // The capacity is defined even for an empty database. In that case
  // preserve the index and all four pieces of the nonce.
  unsigned shift = 0;
  for (Value reg : {arch.r11, arch.r12, arch.r13, arch.r14}) {
    Value part =
        b.trunc(word, b.lshr(record.getNonce(), b.constant(wide, shift)));
    dests.push_back(reg);
    values.push_back(b.select(ok, part, b.load(reg)));
    shift += 64;
  }
  b.parallelStore(dests, values);
  Value failed = b.ult(b.constant(word, 0), b.load(arch.rax));
  b.store(arch.rflags, getFailureFlags(failed));
}

/// Transfer the version-zero TDSTATE layout. Save-and-clear reads all
/// source registers before committing their reset values.
void X86::Lifter::transferTDState(bool save) {
  const X86 &arch = *inst.arch;
  auto word = b.getI64Type();
  Value base = b.load(arch.rcx);
  auto msr = [&](uint32_t index) -> Value {
    return b.create<x86::MSR>(RefType::get(word),
                              b.constant(b.getI32Type(), index));
  };
  Value la57;
  if (!save) {
    // Canonicalization uses the CPU's maximum width even when the
    // current page tables use fewer bits.
    auto type = b.getI32Type();
    auto features =
        b.create<x86::CPUID>(b.constant(type, 7), b.constant(type, 0));
    la57 =
        b.trunc(b.getI1Type(), b.lshr(features.getEcx(), b.constant(type, 16)));
  }
  SmallVector<Value, 24> dests, values;
  auto transfer = [&](unsigned offset, Value reg) {
    Value slot = b.deref(word, b.add(base, offset));
    auto type = getElementTypeOrSelf(reg.getType());
    if (save) {
      Value old = b.load(reg);
      if (type != word)
        old = b.zext(word, old);
      dests.append({slot, reg});
      values.append({old, b.constant(type, reg == arch.dr6 ? 0xffff0ff0 : 0)});
      return;
    }
    Value data = b.load(slot);
    switch (offset) {
    case 32:
      // DR6 bit 12 and the upper dword are reserved zero. Preserve
      // BLD and RTM along with the breakpoint and debug status bits.
      data = b.bitOr(b.bitAnd(data, b.constant(word, 0x1e80f)),
                     b.constant(word, 0xfffe07f0));
      break;
    case 48:
    case 64:
    case 72: {
      auto canonical = [&](unsigned width) {
        return b.sext(word, b.trunc(b.getIntegerType(width), data));
      };
      data = b.select(la57, canonical(57), canonical(48));
      break;
    }
    case 80:
      data = b.trunc(type, data);
      break;
    case 88:
      data = b.bitAnd(data, b.constant(word, 0xffffffff));
      break;
    }
    dests.push_back(reg);
    values.push_back(data);
  };
  transfer(0, arch.dr0);
  transfer(8, arch.dr1);
  transfer(16, arch.dr2);
  transfer(24, arch.dr3);
  transfer(32, arch.dr6);
  transfer(40, arch.cr2);
  transfer(48, msr(0x600));
  transfer(56, msr(0xc0000081));
  transfer(64, msr(0xc0000082));
  transfer(72, msr(0xc0000102));
  transfer(80, arch.tsc_aux);
  transfer(88, msr(0xc0000084));
  b.parallelStore(dests, values);
}
