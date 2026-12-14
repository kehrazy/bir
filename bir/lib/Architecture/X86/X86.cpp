//===- X86.cpp - X86 architecture -----------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "X86Operands.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "llvm/Support/Threading.h"

#define GET_ATTRDEF_CLASSES
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::X86)

static xed_state_t getDecoderState(x86::Mode mode) {
  switch (mode) {
  case x86::Mode::Real16:
    return {XED_MACHINE_MODE_REAL_16, XED_ADDRESS_WIDTH_16b};
  case x86::Mode::Real32:
    return {XED_MACHINE_MODE_REAL_32, XED_ADDRESS_WIDTH_32b};
  case x86::Mode::Legacy16:
    return {XED_MACHINE_MODE_LEGACY_16, XED_ADDRESS_WIDTH_16b};
  case x86::Mode::Legacy32:
    return {XED_MACHINE_MODE_LEGACY_32, XED_ADDRESS_WIDTH_32b};
  case x86::Mode::Compat16:
    return {XED_MACHINE_MODE_LONG_COMPAT_16, XED_ADDRESS_WIDTH_16b};
  case x86::Mode::Compat32:
    return {XED_MACHINE_MODE_LONG_COMPAT_32, XED_ADDRESS_WIDTH_32b};
  case x86::Mode::Long64:
    return {XED_MACHINE_MODE_LONG_64, XED_ADDRESS_WIDTH_64b};
  }
  llvm_unreachable("unknown X86 mode");
}

X86::X86(BIRContext *context, x86::Mode mode, x86::Features features)
    : Architecture("x86", context, TypeID::get<X86>()), mode(mode),
      features(features), state(getDecoderState(mode)),
      linearAddressType(IntegerType::get(context, is64Bit() ? 64 : 32)) {
  static llvm::once_flag init;
  llvm::call_once(init, xed_tables_init);

#define X86_VALUE(name, reg, width)                                            \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"

  switch (xed_state_get_stack_address_width(&state)) {
  case XED_ADDRESS_WIDTH_16b:
    stackPointer = sp;
    framePointer = bp;
    break;
  case XED_ADDRESS_WIDTH_32b:
    stackPointer = esp;
    framePointer = ebp;
    break;
  case XED_ADDRESS_WIDTH_64b:
    stackPointer = rsp;
    framePointer = rbp;
    break;
  default:
    llvm_unreachable("unknown X86 stack width");
  }

  if (!is64Bit()) {
    csbase = addValue("csbase", linearAddressType);
    dsbase = addValue("dsbase", linearAddressType);
    esbase = addValue("esbase", linearAddressType);
    ssbase = addValue("ssbase", linearAddressType);
  }
  fsbase = addValue("fsbase", linearAddressType);
  gsbase = addValue("gsbase", linearAddressType);
}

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

Value X86::getSegmentBase(xed_reg_enum_t segment) const {
  switch (segment) {
  case XED_REG_CS:
    return csbase;
  case XED_REG_DS:
    return dsbase;
  case XED_REG_ES:
    return esbase;
  case XED_REG_SS:
    return ssbase;
  case XED_REG_FS:
    return fsbase;
  case XED_REG_GS:
    return gsbase;
  default:
    return {};
  }
}

FailureOr<X86::DecodedInstruction>
X86::decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view) const {
  xed_decoded_inst_t inst;
  xed_decoded_inst_zero_set_mode(&inst, &state);
  xed3_operand_set_lzcnt(&inst, features.lzcnt);
  xed3_operand_set_tzcnt(&inst, features.tzcnt);
  bytes = bytes.take_front(XED_MAX_INSTRUCTION_BYTES);
  auto error = bytes.empty() ? XED_ERROR_BUFFER_TOO_SHORT
                             : xed_decode(&inst, bytes.data(), bytes.size());
  if (error != XED_ERROR_NONE) {
    auto loc = ByteRangeLoc::get(getContext(), address, bytes.size(), view);
    emitError(loc) << "cannot decode X86 instruction: "
                   << StringRef(xed_error_enum_t2str(error));
    return failure();
  }
  unsigned size = xed_decoded_inst_get_length(&inst);
  auto loc = ByteRangeLoc::get(getContext(), address, size, view);
  auto data = StringAttr::get(
      getContext(),
      StringRef(reinterpret_cast<const char *>(bytes.data()), size));
  // XED retains the input pointer for byte access and disassembly.
  inst._byte_array._dec =
      reinterpret_cast<const uint8_t *>(data.getValue().data());
  return DecodedInstruction{this, loc, data, inst};
}

StringRef X86::DecodedInstruction::getMnemonic() const {
  return xed_iclass_enum_t2str(getIClass());
}

StringRef X86::DecodedInstruction::getIFormName() const {
  return xed_iform_enum_t2str(getIForm());
}

std::string X86::DecodedInstruction::getText() const {
  char text[512];
  if (!xed_format_context(XED_SYNTAX_INTEL, &xed, text, sizeof(text),
                          loc.getOffset(), nullptr, nullptr))
    return getMnemonic().str();
  return text;
}

IntegerAttr X86::DecodedInstruction::getBranchTarget() const {
  if (!xed_decoded_inst_get_branch_displacement_width(&xed))
    return {};

  IntegerType type = target->getLinearAddressType();
  if (!target->is64Bit())
    type = IntegerType::get(
        loc.getContext(), xed_operand_values_get_effective_operand_width(&xed));
  if (getIClass() == XED_ICLASS_JMPABS)
    return IntegerAttr::get(type,
                            xed_decoded_inst_get_branch_displacement(&xed));
  uint64_t next = loc.getOffset() + loc.getLength();
  return IntegerAttr::get(
      type, next + xed_decoded_inst_get_branch_displacement(&xed));
}

IntegerAttr X86::DecodedInstruction::getReturnAddress() const {
  if (getIClass() != XED_ICLASS_CALL_NEAR)
    return {};
  auto type = IntegerType::get(loc.getContext(),
                               xed_decoded_inst_get_operand_width(&xed));
  return IntegerAttr::get(type, loc.getOffset() + loc.getLength());
}

std::optional<int32_t> X86::DecodedInstruction::getStackAdjustment() const {
  switch (getIClass()) {
  case XED_ICLASS_CALL_NEAR:
    return -static_cast<int32_t>(xed_decoded_inst_get_operand_width(&xed) / 8);
  case XED_ICLASS_RET_NEAR: {
    int32_t bytes = xed_decoded_inst_get_operand_width(&xed) / 8;
    if (xed_decoded_inst_get_immediate_width(&xed))
      bytes += xed_decoded_inst_get_unsigned_immediate(&xed);
    return bytes;
  }
  default:
    return std::nullopt;
  }
}

ControlFlow X86::DecodedInstruction::getControlFlow() const {
  switch (getIClass()) {
  case XED_ICLASS_UD0:
  case XED_ICLASS_UD1:
  case XED_ICLASS_UD2:
    return ControlFlow::getTrap();
  default:
    break;
  }
  std::optional<uint64_t> destination;
  if (IntegerAttr address = getBranchTarget())
    destination = address.getValue().getZExtValue();
  switch (xed_decoded_inst_get_category(&xed)) {
  case XED_CATEGORY_COND_BR:
    return ControlFlow::getConditionalJump(destination);
  case XED_CATEGORY_UNCOND_BR:
    return ControlFlow::getJump(destination);
  case XED_CATEGORY_CALL:
    return ControlFlow::getCall(destination);
  case XED_CATEGORY_RET:
    return ControlFlow::getReturn();
  case XED_CATEGORY_INTERRUPT:
    return ControlFlow::getTrap();
  default:
    return ControlFlow::getFallThrough();
  }
}

x86::FlagsAttr X86::DecodedInstruction::getFlags() const {
  const xed_simple_flag_t *info = xed_decoded_inst_get_rflags_info(&xed);
  if (!info)
    return {};

  BIRContext *ctx = loc.getContext();
  auto collect = [ctx](const xed_flag_set_t *flags) {
    SmallVector<Attribute> attrs;
    if (flags->s.cf)
      attrs.push_back(x86::CFAttr::get(ctx));
    if (flags->s.pf)
      attrs.push_back(x86::PFAttr::get(ctx));
    if (flags->s.af)
      attrs.push_back(x86::AFAttr::get(ctx));
    if (flags->s.zf)
      attrs.push_back(x86::ZFAttr::get(ctx));
    if (flags->s.sf)
      attrs.push_back(x86::SFAttr::get(ctx));
    if (flags->s.of)
      attrs.push_back(x86::OFAttr::get(ctx));
    if (flags->s.tf)
      attrs.push_back(x86::TFAttr::get(ctx));
    if (flags->s._if)
      attrs.push_back(x86::IFAttr::get(ctx));
    if (flags->s.df)
      attrs.push_back(x86::DFAttr::get(ctx));
    if (flags->s.iopl)
      attrs.push_back(x86::IOPLAttr::get(ctx));
    if (flags->s.nt)
      attrs.push_back(x86::NTAttr::get(ctx));
    if (flags->s.rf)
      attrs.push_back(x86::RFAttr::get(ctx));
    if (flags->s.vm)
      attrs.push_back(x86::VMAttr::get(ctx));
    if (flags->s.ac)
      attrs.push_back(x86::ACAttr::get(ctx));
    if (flags->s.vif)
      attrs.push_back(x86::VIFAttr::get(ctx));
    if (flags->s.vip)
      attrs.push_back(x86::VIPAttr::get(ctx));
    if (flags->s.id)
      attrs.push_back(x86::IDAttr::get(ctx));
    if (flags->s.fc0)
      attrs.push_back(x86::FC0Attr::get(ctx));
    if (flags->s.fc1)
      attrs.push_back(x86::FC1Attr::get(ctx));
    if (flags->s.fc2)
      attrs.push_back(x86::FC2Attr::get(ctx));
    if (flags->s.fc3)
      attrs.push_back(x86::FC3Attr::get(ctx));
    return attrs;
  };
  auto writes = collect(xed_simple_flag_get_written_flag_set(info));
  auto undefined = collect(xed_simple_flag_get_undefined_flag_set(info));
  switch (getIClass()) {
  case XED_ICLASS_SHL:
  case XED_ICLASS_SHR:
  case XED_ICLASS_SAR:
    if (xed_decoded_inst_get_immediate_width(&xed)) {
      unsigned width = xed_decoded_inst_operand_length_bits(&xed, 0);
      unsigned count = xed_decoded_inst_get_unsigned_immediate(&xed) &
                       (width == 64 ? 63 : 31);
      if (!count)
        return {};
      if (count == 1)
        llvm::erase_if(undefined,
                       [](Attribute flag) { return isa<x86::OFAttr>(flag); });
      if (count >= width && getIClass() != XED_ICLASS_SAR)
        undefined.push_back(x86::CFAttr::get(ctx));
    }
    break;
  default:
    break;
  }
  return x86::FlagsAttr::get(
      ctx, collect(xed_simple_flag_get_read_flag_set(info)), writes, undefined,
      xed_simple_flag_get_may_write(info));
}

// XED describes several MMX operands as undivided quadwords.
static unsigned getElementWidth(const xed_decoded_inst_t *inst, unsigned i) {
  switch (xed_decoded_inst_get_iclass(inst)) {
  case XED_ICLASS_PSHUFB:
  case XED_ICLASS_VPSHUFB:
  case XED_ICLASS_PBLENDVB:
  case XED_ICLASS_PSLLDQ:
  case XED_ICLASS_PSRLDQ:
  case XED_ICLASS_VPSLLDQ:
  case XED_ICLASS_VPSRLDQ:
  case XED_ICLASS_PALIGNR:
  case XED_ICLASS_VPALIGNR:
  case XED_ICLASS_PAVGB:
  case XED_ICLASS_VPAVGB:
  case XED_ICLASS_PMOVMSKB:
  case XED_ICLASS_VPMOVMSKB:
  case XED_ICLASS_PADDB:
  case XED_ICLASS_PSUBB:
  case XED_ICLASS_PCMPEQB:
  case XED_ICLASS_PCMPGTB:
  case XED_ICLASS_PABSB:
  case XED_ICLASS_PSIGNB:
  case XED_ICLASS_PADDSB:
  case XED_ICLASS_PADDUSB:
  case XED_ICLASS_PSUBSB:
  case XED_ICLASS_PSUBUSB:
  case XED_ICLASS_PMINSB:
  case XED_ICLASS_PMINUB:
  case XED_ICLASS_PMAXSB:
  case XED_ICLASS_PMAXUB:
  case XED_ICLASS_PUNPCKHBW:
  case XED_ICLASS_PUNPCKLBW:
    return 8;
  case XED_ICLASS_PHADDW:
  case XED_ICLASS_PHADDSW:
  case XED_ICLASS_PHSUBW:
  case XED_ICLASS_PHSUBSW:
  case XED_ICLASS_VPHADDW:
  case XED_ICLASS_VPHADDSW:
  case XED_ICLASS_VPHSUBW:
  case XED_ICLASS_VPHSUBSW:
  case XED_ICLASS_PAVGW:
  case XED_ICLASS_VPAVGW:
  case XED_ICLASS_PMULHW:
  case XED_ICLASS_PMULHUW:
  case XED_ICLASS_PMULHRSW:
  case XED_ICLASS_VPMULHW:
  case XED_ICLASS_VPMULHUW:
  case XED_ICLASS_VPMULHRSW:
  case XED_ICLASS_PADDW:
  case XED_ICLASS_PSUBW:
  case XED_ICLASS_PCMPEQW:
  case XED_ICLASS_PCMPGTW:
  case XED_ICLASS_PABSW:
  case XED_ICLASS_PSIGNW:
  case XED_ICLASS_PSRAW:
  case XED_ICLASS_PSLLW:
  case XED_ICLASS_PSRLW:
  case XED_ICLASS_PADDSW:
  case XED_ICLASS_PADDUSW:
  case XED_ICLASS_PSUBSW:
  case XED_ICLASS_PSUBUSW:
  case XED_ICLASS_PMINSW:
  case XED_ICLASS_PMINUW:
  case XED_ICLASS_PMAXSW:
  case XED_ICLASS_PMAXUW:
  case XED_ICLASS_PUNPCKHWD:
  case XED_ICLASS_PUNPCKLWD:
  case XED_ICLASS_PMULLW:
    return 16;
  case XED_ICLASS_VMASKMOVPS:
  case XED_ICLASS_VPMASKMOVD:
  case XED_ICLASS_MOVSLDUP:
  case XED_ICLASS_VMOVSLDUP:
  case XED_ICLASS_MOVSHDUP:
  case XED_ICLASS_VMOVSHDUP:
  case XED_ICLASS_HADDPS:
  case XED_ICLASS_HSUBPS:
  case XED_ICLASS_ADDSUBPS:
  case XED_ICLASS_VHADDPS:
  case XED_ICLASS_VHSUBPS:
  case XED_ICLASS_VADDSUBPS:
  case XED_ICLASS_PHADDD:
  case XED_ICLASS_PHSUBD:
  case XED_ICLASS_VPHADDD:
  case XED_ICLASS_VPHSUBD:
  case XED_ICLASS_PADDD:
  case XED_ICLASS_PSUBD:
  case XED_ICLASS_PCMPEQD:
  case XED_ICLASS_PCMPGTD:
  case XED_ICLASS_PABSD:
  case XED_ICLASS_PSIGND:
  case XED_ICLASS_PSRAD:
  case XED_ICLASS_PSLLD:
  case XED_ICLASS_PSRLD:
  case XED_ICLASS_PMINSD:
  case XED_ICLASS_PMINUD:
  case XED_ICLASS_PMAXSD:
  case XED_ICLASS_PMAXUD:
  case XED_ICLASS_PUNPCKHDQ:
  case XED_ICLASS_PUNPCKLDQ:
    return 32;
  case XED_ICLASS_VMASKMOVPD:
  case XED_ICLASS_VPMASKMOVQ:
  case XED_ICLASS_MOVDDUP:
  case XED_ICLASS_VMOVDDUP:
  case XED_ICLASS_HADDPD:
  case XED_ICLASS_HSUBPD:
  case XED_ICLASS_ADDSUBPD:
  case XED_ICLASS_VHADDPD:
  case XED_ICLASS_VHSUBPD:
  case XED_ICLASS_VADDSUBPD:
  case XED_ICLASS_PMULDQ:
  case XED_ICLASS_PMULUDQ:
  case XED_ICLASS_VPMULDQ:
  case XED_ICLASS_VPMULUDQ:
  case XED_ICLASS_PSLLQ:
  case XED_ICLASS_PSRLQ:
  case XED_ICLASS_PUNPCKHQDQ:
  case XED_ICLASS_PUNPCKLQDQ:
    return 64;
  default:
    return xed_decoded_inst_operand_element_size_bits(inst, i);
  }
}

// Mask registers are 64 bits wide even when the instruction uses a byte.
static IntegerType getMaskOperandType(Builder &b, xed_iclass_enum_t iclass) {
  switch (iclass) {
  case XED_ICLASS_KADDB:
  case XED_ICLASS_KANDB:
  case XED_ICLASS_KANDNB:
  case XED_ICLASS_KMOVB:
  case XED_ICLASS_KNOTB:
  case XED_ICLASS_KORB:
  case XED_ICLASS_KXORB:
  case XED_ICLASS_KXNORB:
  case XED_ICLASS_KSHIFTLB:
  case XED_ICLASS_KSHIFTRB:
    return b.getI8Type();
  case XED_ICLASS_KADDW:
  case XED_ICLASS_KANDW:
  case XED_ICLASS_KANDNW:
  case XED_ICLASS_KMOVW:
  case XED_ICLASS_KNOTW:
  case XED_ICLASS_KORW:
  case XED_ICLASS_KXORW:
  case XED_ICLASS_KXNORW:
  case XED_ICLASS_KSHIFTLW:
  case XED_ICLASS_KSHIFTRW:
    return b.getI16Type();
  case XED_ICLASS_KADDD:
  case XED_ICLASS_KANDD:
  case XED_ICLASS_KANDND:
  case XED_ICLASS_KMOVD:
  case XED_ICLASS_KNOTD:
  case XED_ICLASS_KORD:
  case XED_ICLASS_KXORD:
  case XED_ICLASS_KXNORD:
  case XED_ICLASS_KSHIFTLD:
  case XED_ICLASS_KSHIFTRD:
    return b.getI32Type();
  case XED_ICLASS_KADDQ:
  case XED_ICLASS_KANDQ:
  case XED_ICLASS_KANDNQ:
  case XED_ICLASS_KMOVQ:
  case XED_ICLASS_KNOTQ:
  case XED_ICLASS_KORQ:
  case XED_ICLASS_KXORQ:
  case XED_ICLASS_KXNORQ:
  case XED_ICLASS_KSHIFTLQ:
  case XED_ICLASS_KSHIFTRQ:
    return b.getI64Type();
  default:
    return {};
  }
}

/// Number reads and writes independently. A read-modify-write destination
/// occupies both lists. An APX new data destination occupies only the latter.
LogicalResult X86::Operands::decode(const DecodedInstruction &inst) {
  Builder b(inst.loc.getContext());
  const auto *xed = &inst.xed;
  const auto *instruction = xed_decoded_inst_inst(xed);
  maskType = getMaskOperandType(b, inst.getIClass());
  scalar = xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_SIMD_SCALAR);
  vectorLength = xed_decoded_inst_vector_length_bits(xed);
  if (unsigned control = xed3_operand_get_roundc(xed))
    roundingMode = b.getIntegerAttr(b.getI2Type(), control - 1);
  for (unsigned i = 0, e = xed_inst_noperands(instruction); i != e; ++i) {
    const auto *operand = xed_inst_operand(instruction, i);
    if (xed_operand_operand_visibility(operand) == XED_OPVIS_SUPPRESSED)
      continue;

    xed_operand_enum_t kind = xed_operand_name(operand);
    if (kind == XED_OPERAND_IMM0) {
      auto type =
          inst.getIClass() == XED_ICLASS_INT
              ? b.getI8Type()
              : b.getIntegerType(xed_decoded_inst_get_operand_width(xed));
      uint64_t bits = xed_decoded_inst_get_immediate_is_signed(xed)
                          ? xed_decoded_inst_get_signed_immediate(xed)
                          : xed_decoded_inst_get_unsigned_immediate(xed);
      if (xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_IMPLICIT_ONE))
        bits = 1;
      inputs.emplace_back(b.getIntegerAttr(type, bits));
      continue;
    }
    if (kind == XED_OPERAND_RELBR || kind == XED_OPERAND_ABSBR) {
      inputs.emplace_back(inst.getBranchTarget());
      continue;
    }

    Storage storage;
    if (xed_operand_is_register(kind)) {
      auto reg = xed_decoded_inst_get_reg(xed, kind);
      if (xed_decoded_inst_get_category(xed) == XED_CATEGORY_SETCC &&
          xed_decoded_inst_is_apx_zu(xed))
        reg = xed_get_largest_enclosing_register(reg);
      Value value = inst.target->getValue(reg);
      if (!value)
        return emitError(inst.loc)
               << "cannot lift register " << StringRef(xed_reg_enum_t2str(reg));
      // The EVEX writemask qualifies the access. It does not occupy a
      // source slot, even in the unmasked (k0) encoding.
      if (i == 1 &&
          xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MASKOP_EVEX) &&
          xed_reg_class(reg) == XED_REG_CLASS_MASK) {
        if (xed_decoded_inst_masking(xed)) {
          mask = value;
          maskAsControl = xed_decoded_inst_get_attribute(
              xed, XED_ATTRIBUTE_MASK_AS_CONTROL);
          zeroing = xed_decoded_inst_zeroing(xed);
        }
        continue;
      }
      switch (xed_reg_class(reg)) {
      case XED_REG_CLASS_MASK:
        maskDestination = xed_operand_written(operand);
        break;
      case XED_REG_CLASS_MMX:
      case XED_REG_CLASS_XMM:
      case XED_REG_CLASS_YMM:
      case XED_REG_CLASS_ZMM: {
        // Widening instructions and broadcasts read a narrower source.
        // The first vector operand determines the result shape.
        if (vectorType)
          break;
        unsigned width = cast<IntegerType>(value.getType()).getWidth();
        unsigned bits = getElementWidth(xed, i);
        if (!bits || width % bits)
          return emitError(inst.loc)
                 << "invalid element width for " << inst.getIFormName();
        Type element = b.getIntegerType(bits);
        if (xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MXCSR) &&
            (bits == 16 || bits == 32 || bits == 64))
          element = FloatType::get(b.getContext(), bits);
        vectorType = b.getVectorType({scalar ? 1u : width / bits}, element);
        break;
      }
      default:
        break;
      }
      storage = value;
    } else if (kind == XED_OPERAND_MEM0 || kind == XED_OPERAND_AGEN) {
      if (failed(memory.decode(inst, 0)))
        return failure();
      storage = &memory;
    } else {
      return emitError(inst.loc)
             << "cannot lift operand " << i << " of " << inst.getIFormName();
    }
    if (xed_operand_read(operand))
      inputs.emplace_back(storage);
    if (xed_operand_written(operand))
      outputs.push_back(storage);
  }
  switch (inst.getIClass()) {
  case XED_ICLASS_PUSH:
  case XED_ICLASS_POP:
  case XED_ICLASS_LEAVE:
    stackType = b.getIntegerType(xed_decoded_inst_get_operand_width(xed));
    break;
  case XED_ICLASS_JCXZ:
  case XED_ICLASS_JECXZ:
  case XED_ICLASS_JRCXZ:
  case XED_ICLASS_LOOP:
  case XED_ICLASS_LOOPE:
  case XED_ICLASS_LOOPNE:
    counter =
        inst.target->getValue(xed_decoded_inst_get_reg(xed, XED_OPERAND_REG0));
    if (!counter)
      return emitError(inst.loc, "missing loop counter");
    break;
  // MASKMOV uses a suppressed memory operand based on (E)DI or RDI.
  case XED_ICLASS_MASKMOVQ:
  case XED_ICLASS_MASKMOVDQU:
  case XED_ICLASS_VMASKMOVDQU:
    if (failed(memory.decode(inst, 0)))
      return failure();
    outputs.push_back(&memory);
    break;
  default:
    break;
  }
  // Scalar VEX and EVEX operations copy the high XMM lanes from the first
  // source. In legacy arithmetic and FMA3 this is the old destination.
  if (scalar && vectorType && inputs.size() >= 2 &&
      xed_decoded_inst_get_category(xed) != XED_CATEGORY_FMA4)
    if (auto *source = std::get_if<Storage>(&inputs.front()))
      upperSource = dyn_cast<Value>(*source);
  if (vectorType && memory.elementType) {
    broadcast = xed_decoded_inst_is_broadcast(xed);
    // A writemask need not suppress reads of inactive source elements.
    memory.masked = mask && xed_decoded_inst_get_attribute(
                                xed, XED_ATTRIBUTE_MEMORY_FAULT_SUPPRESSION);
    if (broadcast) {
      memory.elementType = vectorType.getElementType();
      if (memory.masked)
        memory.elementType = b.getVectorType({1}, memory.elementType);
    } else if (!broadcast && haveSameBitWidth(memory.elementType, vectorType))
      memory.elementType = vectorType;
  }
  return success();
}

LogicalResult
X86::Operands::MemoryOperand::decode(const DecodedInstruction &inst,
                                     unsigned number) {
  Builder b(inst.loc.getContext());
  const auto *xed = &inst.xed;
  offsetType =
      b.getIntegerType(xed_decoded_inst_get_memop_address_width(xed, number));
  if (inst.getIClass() != XED_ICLASS_LEA) {
    unsigned size = xed_decoded_inst_get_memory_operand_length(xed, number);
    if (!size)
      return emitError(inst.loc)
             << "unknown memory operand size for " << inst.getIFormName();
    elementType = b.getIntegerType(8 * size);
    segmentBase =
        inst.target->getSegmentBase(xed_decoded_inst_get_seg_reg(xed, number));
  }
  displacement = xed_decoded_inst_get_memory_displacement(xed, number);
  scale = xed_decoded_inst_get_scale(xed, number);
  auto baseReg = xed_decoded_inst_get_base_reg(xed, number);
  if (baseReg == XED_REG_RIP || baseReg == XED_REG_EIP)
    displacement += inst.loc.getOffset() + inst.loc.getLength();
  else if (baseReg != XED_REG_INVALID) {
    base = inst.target->getValue(baseReg);
    if (!base)
      return emitError(inst.loc) << "cannot lift address base "
                                 << StringRef(xed_reg_enum_t2str(baseReg));
  }
  auto indexReg = xed_decoded_inst_get_index_reg(xed, number);
  if (indexReg != XED_REG_INVALID) {
    index = inst.target->getValue(indexReg);
    if (!index)
      return emitError(inst.loc) << "cannot lift address index "
                                 << StringRef(xed_reg_enum_t2str(indexReg));
  }
  return success();
}

void x86::CPUID::print(OpAsmPrinter &printer) {
  printer << "cpuid(" << getLeaf() << ", " << getSubleaf() << ')';
}

void x86::FlagsAttr::print(AsmPrinter &printer) const {
  printer << '#' << name << "<read = [";
  llvm::interleaveComma(getReadFlags(), printer);
  printer << "], written = [";
  llvm::interleaveComma(getWrittenFlags(), printer);
  printer << "], undefined = [";
  llvm::interleaveComma(getUndefinedFlags(), printer);
  printer << ']';
  if (isConditional())
    printer << ", conditional";
  printer << '>';
}

bool x86::FlagsAttr::isConditional() const { return getConditional(); }

bool x86::FlagsAttr::supportsProducer(Instruction *producer) const {
  if (!producer ||
      !isa<Add, Sub, AddCarry, SubBorrow, Shl, LShr, AShr, And, Or, Xor, CtPop,
           CountLeadingZeros, CountTrailingZeros>(producer) ||
      producer->getNumResults() != 1)
    return false;
  auto type =
      dyn_cast_if_present<IntegerType>(producer->getResult(0).getType());
  if (!type)
    return false;
  unsigned width = type.getWidth();
  return width == 8 || width == 16 || width == 32 || width == 64;
}

/// Combine only the flag bits required by the requested condition code.
static FailureOr<Value>
buildCondition(OpBuilder &b, Attribute condition,
               llvm::function_ref<Value(Attribute)> read) {
  using namespace x86;
  auto cf = [&]() { return read(b.getAttr<CFAttr>()); };
  auto zf = [&]() { return read(b.getAttr<ZFAttr>()); };
  auto sf = [&]() { return read(b.getAttr<SFAttr>()); };
  auto of = [&]() { return read(b.getAttr<OFAttr>()); };
  Value bit;
  if (isa<OverflowAttr, NoOverflowAttr>(condition))
    bit = of();
  else if (isa<BelowAttr, AboveEqualAttr>(condition))
    bit = cf();
  else if (isa<EqualAttr, NotEqualAttr>(condition))
    bit = zf();
  else if (isa<BelowEqualAttr, AboveAttr>(condition))
    bit = b.bitOr(cf(), zf());
  else if (isa<SignAttr, NoSignAttr>(condition))
    bit = sf();
  else if (isa<ParityAttr, NoParityAttr>(condition))
    bit = read(b.getAttr<PFAttr>());
  else if (isa<LessAttr, GreaterEqualAttr, LessEqualAttr, GreaterAttr>(
               condition)) {
    bit = b.bitXor(sf(), of());
    if (isa<LessEqualAttr, GreaterAttr>(condition))
      bit = b.bitOr(bit, zf());
  } else
    return failure();

  if (isa<NoOverflowAttr, AboveEqualAttr, NotEqualAttr, AboveAttr, NoSignAttr,
          NoParityAttr, GreaterEqualAttr, GreaterAttr>(condition))
    bit = b.bitXor(bit, b.constant(b.getI1Type(), 1));
  return bit;
}

/// PF is even parity of the low byte, independent of operand width.
static Value getParity(OpBuilder &b, Value value) {
  if (value.getType() != b.getI8Type())
    value = b.trunc(b.getI8Type(), value);
  Value odd = b.trunc(b.getI1Type(), b.ctpop(value));
  return b.eq(odd, b.constant(b.getI1Type(), 0));
}

static Value getShiftFlag(OpBuilder &b, Instruction *shift, Attribute flag) {
  Value input = shift->getOperand(0);
  Value count = shift->getOperand(1);
  Value result = shift->getResult(0);
  auto type = cast<IntegerType>(input.getType());
  auto sign = [&](Value x) -> Value { return b.slt(x, b.constant(type, 0)); };
  if (isa<x86::ZFAttr>(flag))
    return b.eq(result, b.constant(type, 0));
  if (isa<x86::SFAttr>(flag))
    return sign(result);
  if (isa<x86::PFAttr>(flag))
    return getParity(b, result);
  if (isa<x86::OFAttr>(flag)) {
    if (isa<AShr>(shift))
      return b.constant(b.getI1Type(), 0);
    if (isa<LShr>(shift))
      return sign(input);
    return sign(b.bitXor(input, result));
  }

  // The carry is the last bit shifted out.
  Value previous = b.sub(count, 1);
  if (isa<Shl>(shift))
    return sign(b.shl(input, previous));
  Value bits = isa<LShr>(shift) ? Value(b.lshr(input, previous))
                                : Value(b.ashr(input, previous));
  return b.trunc(b.getI1Type(), bits);
}

FailureOr<Value>
x86::FlagsAttr::materializeCondition(OpBuilder &builder, Instruction *producer,
                                     Attribute condition) const {
  if (!producer || !condition || builder.getContext() != getContext() ||
      producer->getContext() != getContext() ||
      condition.getContext() != getContext() || isConditional() ||
      !supportsProducer(producer) ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return failure();

  auto effects = dyn_cast<FlagsInterface>(producer);
  auto predicate = dyn_cast<FlagConditionAttrInterface>(condition);
  if (!effects || effects.getFlagsAttr() != *this || !predicate)
    return failure();
  for (Attribute flag : predicate.getFlagEffects().getReadFlags())
    if (!llvm::is_contained(getWrittenFlags(), flag) ||
        llvm::is_contained(getUndefinedFlags(), flag))
      return failure();

  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value result = producer->getResult(0);
  Type type = result.getType();
  Value lhs = producer->getOperand(0);
  if (isa<Shl, LShr, AShr>(producer))
    return buildCondition(b, condition, [&](Attribute flag) {
      return getShiftFlag(b, producer, flag);
    });
  if (isa<CtPop, CountLeadingZeros, CountTrailingZeros>(producer)) {
    return buildCondition(b, condition, [&](Attribute flag) -> Value {
      if (isa<ZFAttr>(flag))
        return b.eq(result, b.constant(type, 0));
      if (isa<CFAttr>(flag) && !isa<CtPop>(producer))
        return b.eq(lhs, b.constant(type, 0));
      return b.constant(b.getI1Type(), 0);
    });
  }

  Value rhs = producer->getOperand(1);
  bool subtract = isa<Sub, SubBorrow>(producer);
  bool withCarry = isa<AddCarry, SubBorrow>(producer);
  bool logical = isa<And, Or, Xor>(producer);

  // Compare the original operands even if the difference wraps.
  if (subtract && !withCarry) {
    if (isa<LessAttr>(condition))
      return b.slt(lhs, rhs).getResult();
    if (isa<GreaterAttr>(condition))
      return b.slt(rhs, lhs).getResult();
    if (isa<AboveAttr>(condition))
      return b.ult(rhs, lhs).getResult();
    if (isa<LessEqualAttr, GreaterEqualAttr, BelowEqualAttr>(condition)) {
      Value inverse;
      if (isa<BelowEqualAttr>(condition))
        inverse = b.ult(rhs, lhs);
      else if (isa<LessEqualAttr>(condition))
        inverse = b.slt(rhs, lhs);
      else
        inverse = b.slt(lhs, rhs);
      return b.bitXor(inverse, b.constant(b.getI1Type(), 1)).getResult();
    }
  }
  if (logical && isa<LessAttr>(condition))
    return b.slt(result, b.constant(type, 0)).getResult();

  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<ZFAttr>(flag)) {
      if (subtract && !withCarry)
        return b.eq(lhs, rhs);
      return b.eq(result, b.constant(type, 0));
    }
    if (isa<SFAttr>(flag))
      return b.slt(result, b.constant(type, 0));
    if (isa<PFAttr>(flag))
      return getParity(b, result);
    if (logical)
      return b.constant(b.getI1Type(), 0);
    // ADOX uses OF for an independent unsigned carry chain.
    if (isa<CFAttr>(flag) ||
        (withCarry && llvm::is_contained(getReadFlags(), flag))) {
      Value a = subtract ? lhs : result;
      Value other = subtract ? rhs : lhs;
      Value carry = b.ult(a, other);
      if (!withCarry)
        return carry;
      Value incoming = producer->getOperand(2);
      return b.bitOr(carry, b.bitAnd(incoming, b.eq(a, other)));
    }
    // Overflow requires the result to change the sign of the left operand.
    // The inputs must have opposite signs for subtraction and equal signs
    // for addition.
    Value signChange = b.bitXor(lhs, result);
    Value other = b.bitXor(subtract ? lhs : result, rhs);
    return b.slt(b.bitAnd(signChange, other), b.constant(type, 0));
  });
}

static FailureOr<Value> materializeFlag(OpBuilder &b, Instruction *producer,
                                        Attribute flag) {
  Attribute test;
  if (isa<x86::CFAttr>(flag))
    test = b.getAttr<x86::BelowAttr>();
  else if (isa<x86::ZFAttr>(flag))
    test = b.getAttr<x86::EqualAttr>();
  else if (isa<x86::SFAttr>(flag))
    test = b.getAttr<x86::SignAttr>();
  else if (isa<x86::OFAttr>(flag))
    test = b.getAttr<x86::OverflowAttr>();
  else
    test = b.getAttr<x86::ParityAttr>();
  return cast<FlagsInterface>(producer).materializeCondition(b, test);
}

static Value applyConditionalShift(OpBuilder &builder, Instruction *shift,
                                   Attribute flag, Value previous) {
  ImplicitLocOpBuilder b(shift->getLoc(), builder);
  Value count = shift->getOperand(1);
  auto type = cast<IntegerType>(count.getType());
  Value value = getShiftFlag(b, shift, flag);
  if (isa<x86::OFAttr>(flag)) {
    Value one = b.eq(count, b.constant(type, 1));
    value = b.select(one, value, b.unknown(b.getI1Type()));
  } else if (isa<x86::CFAttr>(flag) && !isa<AShr>(shift) &&
             type.getWidth() < 32) {
    Value inRange = b.ult(count, b.constant(type, type.getWidth()));
    value = b.select(inRange, value, b.unknown(b.getI1Type()));
  }
  return b.select(b.eq(count, b.constant(type, 0)), previous, value);
}

FailureOr<Value>
X86::InstructionStream::getCondition(OpBuilder &b,
                                     FlagConditionAttrInterface predicate) {
  if (!predicate || predicate.getContext() != target.getContext() ||
      b.getContext() != target.getContext())
    return failure();
  if (Value cached = conditions.lookup(predicate))
    return cached;

  ArrayRef<Attribute> flags = predicate.getFlagEffects().getReadFlags();
  if (flags.empty())
    return failure();

  // When one producer determines the condition, let it fold comparisons
  // directly to the original operands.
  auto definiteWriter = [&](Attribute flag) -> Instruction * {
    auto it = writers.find(flag);
    if (it == writers.end() || !it->second.conditional.empty())
      return nullptr;
    return it->second.writer.value_or(nullptr);
  };
  auto *producer = definiteWriter(flags.front());
  if (producer && llvm::all_of(flags, [&](Attribute flag) {
        return definiteWriter(flag) == producer;
      })) {
    auto writer = cast<FlagsInterface>(producer);
    auto result = writer.materializeCondition(b, predicate);
    if (succeeded(result))
      conditions[predicate] = *result;
    return result;
  }

  // Partial writes such as INC can leave CF and ZF with different owners.
  // Read only live-in bits from RFLAGS. An undefined write kills a live-in.
  llvm::SmallDenseMap<Attribute, Value, 4> bits;
  Value incoming;
  for (Attribute flag : flags) {
    const auto &state = writers[flag];
    if (!state.writer) {
      if (!incoming)
        incoming = b.load(target.rflags);
      unsigned shift = isa<x86::CFAttr>(flag)   ? 0
                       : isa<x86::PFAttr>(flag) ? 2
                       : isa<x86::ZFAttr>(flag) ? 6
                       : isa<x86::SFAttr>(flag) ? 7
                                                : 11;
      Value value = incoming;
      if (shift)
        value = b.lshr(value, b.constant(value.getType(), shift));
      bits[flag] = b.trunc(b.getI1Type(), value);
    } else if (!*state.writer) {
      if (state.conditional.empty())
        return failure();
      bits[flag] = b.unknown(b.getI1Type());
    } else {
      auto bit = materializeFlag(b, *state.writer, flag);
      if (failed(bit))
        return failure();
      bits[flag] = *bit;
    }
    for (Instruction *shift : state.conditional)
      bits[flag] = applyConditionalShift(b, shift, flag, bits[flag]);
  }
  auto result = buildCondition(
      b, predicate, [&](Attribute flag) { return bits.lookup(flag); });
  if (succeeded(result))
    conditions[predicate] = *result;
  return result;
}
