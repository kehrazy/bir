//===- X86.cpp - X86 architecture -----------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "IL/X86Flags.h"
#include "X86Operands.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/Support/Threading.h"

using namespace bir;

void X86::registerLifter(BIRContext &context) {
  context.attachInterface<LiftingInterface::Model<X86>>();
}

LogicalResult X86::lift(ArrayRef<uint8_t> bytes, uint64_t address,
                        OpBuilder &builder, LiftCallback emit) const {
  InstructionStream stream(*this);
  while (!bytes.empty()) {
    auto inst = decode(bytes, address);
    if (failed(inst))
      return failure();
    auto root = stream.lift(*inst, builder);
    if (failed(root) ||
        failed(emit(*root, inst->getMnemonic(), inst->getIFormName())))
      return failure();
    auto length = inst->loc.getLength();
    bytes = bytes.drop_front(length);
    address += length;
  }
  return success();
}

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

static Value getInput(const X86 *arch, xed_reg_enum_t reg) {
  if (reg >= XED_REG_ST0 && reg <= XED_REG_ST7)
    return arch->st[reg - XED_REG_ST0];
  if (reg >= XED_REG_TMM0 && reg <= XED_REG_TMM7)
    return arch->tmm[reg - XED_REG_TMM0];
  switch (reg) {
#define X86_VALUE(name, id, width)                                             \
  case id:                                                                     \
    return arch->name;
#include "bir/Architecture/X86/X86Values.def"
  default:
    return {};
  }
}

static Value getSegmentBase(const X86 *arch, xed_reg_enum_t segment) {
  switch (segment) {
  case XED_REG_CS:
    return arch->csbase;
  case XED_REG_DS:
    return arch->dsbase;
  case XED_REG_ES:
    return arch->esbase;
  case XED_REG_SS:
    return arch->ssbase;
  case XED_REG_FS:
    return arch->fsbase;
  case XED_REG_GS:
    return arch->gsbase;
  default:
    return {};
  }
}

FailureOr<X86::DecodedInstruction>
X86::decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view) const {
  static llvm::once_flag init;
  llvm::call_once(init, xed_tables_init);
  xed_state_t state = getDecoderState(mode);
  xed_decoded_inst_t inst;
  xed_decoded_inst_zero_set_mode(&inst, &state);
  xed3_operand_set_lzcnt(&inst, features.lzcnt);
  xed3_operand_set_tzcnt(&inst, features.tzcnt);
  xed3_operand_set_prefetchit(&inst, features.prefetchIT);
  xed3_operand_set_prefetchrst(&inst, features.movrs);
  xed3_operand_set_cldemote(&inst, features.cldemote);
  xed3_operand_set_wbnoinvd(&inst, features.wbnoinvd);
  xed3_operand_set_p4(&inst, features.pause);
  xed3_operand_set_mpxmode(&inst, features.mpx);
  xed3_operand_set_cet(&inst, features.cet);
  xed3_operand_set_ibhf(&inst, features.ibhf);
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

  // The immediate far forms carry an absolute offset and a selector.
  // In protected mode a gate may even replace the encoded offset.
  if (xed_decoded_inst_get_attribute(&xed, XED_ATTRIBUTE_FAR_XFER)) {
    if (!arch->isRealMode())
      return {};
    uint64_t base = xed_decoded_inst_get_unsigned_immediate(&xed) << 4;
    unsigned width = 8 * xed_decoded_inst_get_branch_displacement_width(&xed);
    uint64_t offset = xed_decoded_inst_get_branch_displacement(&xed);
    return IntegerAttr::get(
        arch->getLinearAddressType(),
        base + (offset & llvm::maskTrailingOnes<uint64_t>(width)));
  }

  IntegerType type = arch->getLinearAddressType();
  // XBEGIN sign-extends rel16 to EIP even outside 64-bit mode.
  if (!arch->is64Bit() && getIClass() != XED_ICLASS_XBEGIN)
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
  case XED_ICLASS_SKINIT:
    return ControlFlow::getJump();
  case XED_ICLASS_VMMCALL:
  case XED_ICLASS_VMCALL:
  case XED_ICLASS_TDCALL:
  case XED_ICLASS_SEAMCALL:
    return ControlFlow::getCall(std::nullopt);
  case XED_ICLASS_VMLAUNCH:
  case XED_ICLASS_VMRESUME:
  case XED_ICLASS_XABORT:
  case XED_ICLASS_XSUSLDTRK:
  case XED_ICLASS_XRESLDTRK:
    return ControlFlow::getConditionalJump(std::nullopt);
  case XED_ICLASS_ERETS:
  case XED_ICLASS_SEAMRET:
  case XED_ICLASS_ERETU:
  case XED_ICLASS_RSM:
  case XED_ICLASS_UIRET:
    return ControlFlow::getReturn();
  case XED_ICLASS_UD0:
  case XED_ICLASS_UD1:
  case XED_ICLASS_UD2:
  case XED_ICLASS_UDB:
    return ControlFlow::getTrap();
  case XED_ICLASS_AAM:
    if (!xed_decoded_inst_get_unsigned_immediate(&xed))
      return ControlFlow::getTrap();
    return ControlFlow::getFallThrough();
  case XED_ICLASS_PBNDKB:
  case XED_ICLASS_PCONFIG:
  case XED_ICLASS_GETSEC:
  case XED_ICLASS_ENCLV:
  case XED_ICLASS_ENCLU:
  case XED_ICLASS_ENCLS:
  case XED_ICLASS_SEAMOPS:
  case XED_ICLASS_BOUND:
  case XED_ICLASS_VMRUN:
  case XED_ICLASS_VMLOAD:
  case XED_ICLASS_VMSAVE:
  case XED_ICLASS_VMFUNC:
  case XED_ICLASS_AESENC128KL:
  case XED_ICLASS_AESENC256KL:
  case XED_ICLASS_AESDEC128KL:
  case XED_ICLASS_AESDEC256KL:
  case XED_ICLASS_AESENCWIDE128KL:
  case XED_ICLASS_AESENCWIDE256KL:
  case XED_ICLASS_AESDECWIDE128KL:
  case XED_ICLASS_AESDECWIDE256KL:
  case XED_ICLASS_ENCODEKEY128:
  case XED_ICLASS_ENCODEKEY256:
  case XED_ICLASS_LOADIWKEY:
  case XED_ICLASS_VMREAD:
  case XED_ICLASS_REP_MONTMUL:
  case XED_ICLASS_REP_XSHA1:
  case XED_ICLASS_REP_XSHA256:
  case XED_ICLASS_REP_XCRYPTECB:
  case XED_ICLASS_REP_XCRYPTCBC:
  case XED_ICLASS_REP_XCRYPTCFB:
  case XED_ICLASS_REP_XCRYPTCTR:
  case XED_ICLASS_REP_XCRYPTOFB:
  case XED_ICLASS_XSTORE:
  case XED_ICLASS_REP_XSTORE:
  case XED_ICLASS_SENDUIPI:
  case XED_ICLASS_ENQCMD:
  case XED_ICLASS_ENQCMDS:
  case XED_ICLASS_INVPCID:
  case XED_ICLASS_INVLPG:
  case XED_ICLASS_INVLPGA:
  case XED_ICLASS_INVLPGB:
  case XED_ICLASS_TLBSYNC:
  case XED_ICLASS_RDMSRLIST:
  case XED_ICLASS_WRMSRLIST:
  case XED_ICLASS_BNDLDX:
  case XED_ICLASS_BNDSTX:
  case XED_ICLASS_BNDCL:
  case XED_ICLASS_BNDCU:
  case XED_ICLASS_BNDCN:
  case XED_ICLASS_HLT:
  case XED_ICLASS_HRESET:
  case XED_ICLASS_INCSSPD:
  case XED_ICLASS_INCSSPQ:
  case XED_ICLASS_WRSSD:
  case XED_ICLASS_WRSSQ:
  case XED_ICLASS_WRUSSD:
  case XED_ICLASS_WRUSSQ:
  case XED_ICLASS_SETSSBSY:
  case XED_ICLASS_CLRSSBSY:
  case XED_ICLASS_RSTORSSP:
  case XED_ICLASS_SAVEPREVSSP:
  case XED_ICLASS_UMWAIT:
  case XED_ICLASS_TPAUSE:
  case XED_ICLASS_INTO:
    return ControlFlow::getStructured();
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
  case XED_CATEGORY_SYSCALL:
    return ControlFlow::getCall(destination);
  case XED_CATEGORY_RET:
  case XED_CATEGORY_SYSRET:
    return ControlFlow::getReturn();
  case XED_CATEGORY_INTERRUPT:
    return ControlFlow::getTrap();
  default:
    return ControlFlow::getFallThrough();
  }
}

/// APX source conditions use the ordinary condition-code assignments except
/// that the two parity codes denote unconditional true and false.
static FlagConditionAttrInterface
getSourceCondition(BIRContext *context, const xed_decoded_inst_t *inst) {
  switch (xed3_operand_get_scc(inst)) {
  case 0:
    return x86::OverflowAttr::get(context);
  case 1:
    return x86::NoOverflowAttr::get(context);
  case 2:
    return x86::BelowAttr::get(context);
  case 3:
    return x86::AboveEqualAttr::get(context);
  case 4:
    return x86::EqualAttr::get(context);
  case 5:
    return x86::NotEqualAttr::get(context);
  case 6:
    return x86::BelowEqualAttr::get(context);
  case 7:
    return x86::AboveAttr::get(context);
  case 8:
    return x86::SignAttr::get(context);
  case 9:
    return x86::NoSignAttr::get(context);
  case 10:
  case 11:
    return {};
  case 12:
    return x86::LessAttr::get(context);
  case 13:
    return x86::GreaterEqualAttr::get(context);
  case 14:
    return x86::LessEqualAttr::get(context);
  case 15:
    return x86::GreaterAttr::get(context);
  }
  llvm_unreachable("invalid four-bit source condition");
}

x86::FlagsAttr X86::DecodedInstruction::getFlags() const {
  BIRContext *ctx = loc.getContext();
  // XED omits the flag effects of these instructions.
  if (getIClass() == XED_ICLASS_SAVEPREVSSP)
    return x86::FlagsAttr::get(ctx, {x86::CFAttr::get(ctx)}, {}, {}, false);
  if (getIClass() == XED_ICLASS_ENCLU || getIClass() == XED_ICLASS_ENCLS)
    return x86::FlagsAttr::get(
        ctx, {}, x86::ArithmeticBitsAttr::get(ctx).getWrittenFlags(), {}, true);
  if (getIClass() == XED_ICLASS_ENCLV || getIClass() == XED_ICLASS_PBNDKB ||
      getIClass() == XED_ICLASS_CLRSSBSY ||
      getIClass() == XED_ICLASS_RSTORSSP) {
    auto flags = x86::ArithmeticBitsAttr::get(ctx);
    return x86::FlagsAttr::get(ctx, {}, flags.getWrittenFlags(), {}, false);
  }
  const xed_simple_flag_t *info = xed_decoded_inst_get_rflags_info(&xed);
  if (!info)
    return {};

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
  if (xed_decoded_inst_get_attribute(&xed, XED_ATTRIBUTE_DEFAULT_FLAGS)) {
    // XED reports the effects of the comparison alone. Only an
    // unconditional TEST is guaranteed to leave AF undefined.
    ArrayRef<Attribute> reads;
    if (auto condition = getSourceCondition(ctx, &xed))
      reads = condition.getFlagEffects().getReadFlags();
    if (getIClass() != XED_ICLASS_CTESTT)
      undefined.clear();
    return x86::FlagsAttr::get(ctx, reads, writes, undefined, false);
  }
  switch (getIClass()) {
  case XED_ICLASS_POPF:
  case XED_ICLASS_POPFD:
  case XED_ICLASS_POPFQ: {
    // XED reports the wide set of flags for all three operand sizes.
    auto effects =
        x86::getPoppedFlags(ctx, xed_decoded_inst_get_operand_width(&xed));
    return x86::FlagsAttr::get(ctx, effects.getReadFlags(),
                               effects.getWrittenFlags(), {}, false);
  }
  case XED_ICLASS_PUSHF:
  case XED_ICLASS_PUSHFD:
  case XED_ICLASS_PUSHFQ: {
    // PUSHF copies only the low word. VM and RF never reach the stack.
    auto reads = collect(xed_simple_flag_get_read_flag_set(info));
    llvm::erase_if(reads, [&](Attribute flag) {
      return isa<x86::VMAttr, x86::RFAttr>(flag) ||
             (getIClass() == XED_ICLASS_PUSHF &&
              x86::FlagsAttr::getRFlagsBit(flag) >= 16);
    });
    return x86::FlagsAttr::get(ctx, reads, {}, {}, false);
  }
  case XED_ICLASS_BEXTR:
    // Both encodings clear CF and OF. XED marks them undefined for BMI1.
    llvm::erase_if(undefined, [](Attribute flag) {
      return isa<x86::CFAttr, x86::OFAttr>(flag);
    });
    break;
  case XED_ICLASS_ROL:
  case XED_ICLASS_ROR:
  case XED_ICLASS_RCL:
  case XED_ICLASS_RCR:
  case XED_ICLASS_SHLD:
  case XED_ICLASS_SHRD:
  case XED_ICLASS_SHL:
  case XED_ICLASS_SHR:
  case XED_ICLASS_SAR:
    if (xed_decoded_inst_get_immediate_width(&xed)) {
      unsigned width = xed_decoded_inst_operand_length_bits(&xed, 0);
      unsigned count = xed_decoded_inst_get_unsigned_immediate(&xed) &
                       (width == 64 ? 63 : 31);
      if (!count)
        return {};
      if (count > width &&
          (getIClass() == XED_ICLASS_SHLD || getIClass() == XED_ICLASS_SHRD))
        undefined = writes;
      if (count == 1)
        llvm::erase_if(undefined,
                       [](Attribute flag) { return isa<x86::OFAttr>(flag); });
      if (count >= width &&
          (getIClass() == XED_ICLASS_SHL || getIClass() == XED_ICLASS_SHR))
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

// XED describes some packed operands as undivided quadwords or as
// doublewords even when the instruction compares adjacent pairs as i64.
static unsigned getElementWidth(const xed_decoded_inst_t *inst, unsigned i) {
  // XED treats an AES state as an opaque 128-bit block. The round
  // transformations address the bytes of a column-major 4x4 matrix.
  auto category = xed_decoded_inst_get_category(inst);
  if (category == XED_CATEGORY_AES || category == XED_CATEGORY_VAES)
    return 8;
  switch (xed_decoded_inst_get_iclass(inst)) {
  case XED_ICLASS_PSHUFB:
  case XED_ICLASS_VPSHUFB:
  case XED_ICLASS_VPPERM:
  case XED_ICLASS_PBLENDVB:
  case XED_ICLASS_PSLLDQ:
  case XED_ICLASS_PSRLDQ:
  case XED_ICLASS_VPSLLDQ:
  case XED_ICLASS_VPSRLDQ:
  case XED_ICLASS_PALIGNR:
  case XED_ICLASS_VPALIGNR:
  case XED_ICLASS_PAVGB:
  case XED_ICLASS_PAVGUSB:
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
  case XED_ICLASS_VPSHUFHW:
  case XED_ICLASS_VPSHUFLW:
  case XED_ICLASS_PHMINPOSUW:
  case XED_ICLASS_VPHMINPOSUW:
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
  case XED_ICLASS_PMULHRW:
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
  case XED_ICLASS_PSWAPD:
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
  case XED_ICLASS_PCMPEQQ:
  case XED_ICLASS_VPCMPEQQ:
  case XED_ICLASS_PCMPGTQ:
  case XED_ICLASS_VPCMPGTQ:
  case XED_ICLASS_VPSLLVQ:
  case XED_ICLASS_VPSRLVQ:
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
  case XED_ICLASS_KTESTB:
  case XED_ICLASS_KORTESTB:
  case XED_ICLASS_KUNPCKBW:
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
  case XED_ICLASS_KTESTW:
  case XED_ICLASS_KORTESTW:
  case XED_ICLASS_KUNPCKWD:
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
  case XED_ICLASS_KTESTD:
  case XED_ICLASS_KORTESTD:
  case XED_ICLASS_KUNPCKDQ:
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
  case XED_ICLASS_KTESTQ:
  case XED_ICLASS_KORTESTQ:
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

static bool isStringOperation(const xed_decoded_inst_t *inst) {
  auto category = xed_decoded_inst_get_category(inst);
  return category == XED_CATEGORY_STRINGOP ||
         category == XED_CATEGORY_IOSTRINGOP;
}

/// XED hides operands that are implicit in the mnemonic. Some of these
/// still describe data transfers. Keep their declaration order and leave
/// XED's stack bookkeeping to the lifter.
static bool isImplicitDataOperand(const xed_decoded_inst_t *inst,
                                  const xed_operand_t *operand) {
  auto kind = xed_operand_name(operand);
  // SSE4.2 string compares name their lengths and result registers
  // implicitly. XED distinguishes the VEX forms with the STTNI category.
  if ((xed_decoded_inst_get_category(inst) == XED_CATEGORY_STTNI ||
       xed_decoded_inst_get_isa_set(inst) == XED_ISA_SET_SSE42) &&
      xed_operand_is_register(kind)) {
    auto reg = xed_reg_class(xed_decoded_inst_get_reg(inst, kind));
    return reg == XED_REG_CLASS_GPR || reg == XED_REG_CLASS_XMM;
  }
  if (xed_decoded_inst_get_category(inst) == XED_CATEGORY_X87_ALU &&
      xed_operand_is_register(kind))
    return xed_reg_class(xed_decoded_inst_get_reg(inst, kind)) ==
           XED_REG_CLASS_X87;
  auto isGPR = [&]() {
    return kind >= XED_OPERAND_REG0 && kind <= XED_OPERAND_REG8 &&
           xed_reg_class(xed_decoded_inst_get_reg(inst, kind)) ==
               XED_REG_CLASS_GPR;
  };
  if (xed_decoded_inst_get_category(inst) == XED_CATEGORY_KEYLOCKER_WIDE)
    return xed_operand_is_register(kind) &&
           xed_reg_class(xed_decoded_inst_get_reg(inst, kind)) ==
               XED_REG_CLASS_XMM;
  if (isStringOperation(inst)) {
    // The address and segment registers are part of the memory operands.
    // Keep the references, data registers and optional repeat count.
    return kind == XED_OPERAND_MEM0 || kind == XED_OPERAND_MEM1 || isGPR();
  }
  switch (xed_decoded_inst_get_iclass(inst)) {
  case XED_ICLASS_ENCODEKEY128:
  case XED_ICLASS_ENCODEKEY256:
  case XED_ICLASS_LOADIWKEY:
    // Key Locker transfers whole keys and handles via implicit XMM
    // operands. LOADIWKEY also reads the controls from EAX.
    return isGPR() || (xed_operand_is_register(kind) &&
                       xed_reg_class(xed_decoded_inst_get_reg(inst, kind)) ==
                           XED_REG_CLASS_XMM);
  case XED_ICLASS_SHA256RNDS2:
    // The two W + K words come from the low half of XMM0.
    return xed_operand_is_register(kind);
  case XED_ICLASS_LDS:
  case XED_ICLASS_LES:
  case XED_ICLASS_LFS:
  case XED_ICLASS_LGS:
  case XED_ICLASS_LSS:
  case XED_ICLASS_LGDT:
  case XED_ICLASS_LIDT:
  case XED_ICLASS_SGDT:
  case XED_ICLASS_SIDT:
  case XED_ICLASS_LLDT:
  case XED_ICLASS_LTR:
  case XED_ICLASS_SLDT:
  case XED_ICLASS_STR:
    return xed_operand_is_register(kind);
  case XED_ICLASS_XLAT:
    return kind == XED_OPERAND_MEM0 || isGPR();
  case XED_ICLASS_MOVDIR64B:
    return kind == XED_OPERAND_MEM1;
  case XED_ICLASS_CMPXCHG:
  case XED_ICLASS_CMPXCHG_LOCK:
  case XED_ICLASS_CMPXCHG8B:
  case XED_ICLASS_CMPXCHG8B_LOCK:
  case XED_ICLASS_CMPXCHG16B:
  case XED_ICLASS_CMPXCHG16B_LOCK:
  case XED_ICLASS_DIV:
  case XED_ICLASS_IDIV:
  case XED_ICLASS_IMUL:
  case XED_ICLASS_MUL:
  case XED_ICLASS_MULX:
  case XED_ICLASS_INVLPGB:
  case XED_ICLASS_PUSHA:
  case XED_ICLASS_PUSHAD:
  case XED_ICLASS_POPA:
  case XED_ICLASS_POPAD:
    return isGPR();
  default:
    return xed_decoded_inst_get_category(inst) == XED_CATEGORY_RDWRFSGS;
  }
}

static FloatType getFloatElementType(Builder &b,
                                     xed_operand_element_type_enum_t type) {
  switch (type) {
  case XED_OPERAND_ELEMENT_TYPE_SINGLE:
    return b.getF32Type();
  case XED_OPERAND_ELEMENT_TYPE_DOUBLE:
    return b.getF64Type();
  case XED_OPERAND_ELEMENT_TYPE_FLOAT16:
    return b.getF16Type();
  case XED_OPERAND_ELEMENT_TYPE_BFLOAT16:
    return b.getBF16Type();
  case XED_OPERAND_ELEMENT_TYPE_BFLOAT8:
    return b.getF8E5M2Type();
  case XED_OPERAND_ELEMENT_TYPE_HFLOAT8:
    return b.getF8E4M3FNType();
  case XED_OPERAND_ELEMENT_TYPE_UFLOAT8:
    return b.getF8E5M3FNUType();
  case XED_OPERAND_ELEMENT_TYPE_BFLOAT6:
    return b.getF6E3M2FNType();
  case XED_OPERAND_ELEMENT_TYPE_HFLOAT6:
    return b.getF6E2M3FNType();
  case XED_OPERAND_ELEMENT_TYPE_BFLOAT4:
    return b.getF4E2M1FNType();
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
  auto isaSet = xed_decoded_inst_get_isa_set(xed);
  bool indexed = xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_GATHER) ||
                 xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_SCATTER);
  if (xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_LOCKED) ||
      isaSet == XED_ISA_SET_CMPCCXADD || isaSet == XED_ISA_SET_APX_F_CMPCCXADD)
    ordering = b.getAttr<x86::LockedAttr>();
  else if (isaSet == XED_ISA_SET_RAO_INT || isaSet == XED_ISA_SET_APX_F_RAO_INT)
    ordering = b.getAttr<x86::RemoteAtomicAttr>();
  maskType = getMaskOperandType(b, inst.getIClass());
  // XED marks legacy PABSD as SIMD_SCALAR even though every dword
  // participates in the operation, including the upper MMX dword.
  scalar = xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_SIMD_SCALAR) &&
           inst.getIClass() != XED_ICLASS_PABSD;
  vectorLength = xed_decoded_inst_vector_length_bits(xed);
  suppressExceptions = xed3_operand_get_sae(xed);
  auto category = xed_decoded_inst_get_category(xed);
  if (category == XED_CATEGORY_VIA_PADLOCK) {
    const X86 &arch = *inst.arch;
    switch (xed_operand_values_get_effective_address_width(xed)) {
    case 16:
      padLock = {arch.ax, arch.bx, arch.cx, arch.dx, arch.si, arch.di};
      break;
    case 32:
      padLock = {arch.eax, arch.ebx, arch.ecx, arch.edx, arch.esi, arch.edi};
      break;
    case 64:
      padLock = {arch.rax, arch.rbx, arch.rcx, arch.rdx, arch.rsi, arch.rdi};
      break;
    default:
      llvm_unreachable("invalid PadLock address size");
    }
    return success();
  }
  threeDNow = category == XED_CATEGORY_3DNOW;
  x87 = category == XED_CATEGORY_X87_ALU || category == XED_CATEGORY_FCMOV;
  if (xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_DEFAULT_FLAGS)) {
    sourceCondition = getSourceCondition(b.getContext(), xed);
    // Expand DFV into RFLAGS positions. PF mirrors CF and AF is clear.
    unsigned dfv = xed3_operand_get_dfv(xed);
    unsigned bits = (dfv & 1) << x86::CFAttr::getBitPosition() |
                    (dfv & 1) << x86::PFAttr::getBitPosition() |
                    ((dfv >> 1) & 1) << x86::ZFAttr::getBitPosition() |
                    ((dfv >> 2) & 1) << x86::SFAttr::getBitPosition() |
                    (dfv >> 3) << x86::OFAttr::getBitPosition();
    defaultFlags = b.getIntegerAttr(inst.arch->rflags.getType(), bits);
  }
  if (unsigned control = xed3_operand_get_roundc(xed))
    roundingMode = b.getIntegerAttr(b.getI2Type(), control - 1);
  for (unsigned i = 0, e = xed_inst_noperands(instruction); i != e; ++i) {
    const auto *operand = xed_inst_operand(instruction, i);
    auto kind = xed_operand_name(operand);
    if (x87 && xed_operand_is_register(kind)) {
      // XED describes a pop separately from the data operands. Both
      // explicit and implicit stack registers are relative to the old TOP.
      auto reg = xed_decoded_inst_get_reg(xed, kind);
      if (reg == XED_REG_X87POP || reg == XED_REG_X87POP2) {
        x87Pops = reg == XED_REG_X87POP ? 1 : 2;
        continue;
      }
    }
    if (xed_operand_operand_visibility(operand) == XED_OPVIS_SUPPRESSED &&
        !isImplicitDataOperand(xed, operand))
      continue;

    if (kind == XED_OPERAND_IMM1) {
      inputs.emplace_back(
          b.getIntegerAttr(b.getI8Type(), xed3_operand_get_uimm1(xed)));
      continue;
    }
    if (kind == XED_OPERAND_IMM0) {
      auto type = b.getIntegerType(xed_decoded_inst_get_operand_width(xed));
      if (inst.getIClass() == XED_ICLASS_INT ||
          inst.getIClass() == XED_ICLASS_XABORT ||
          inst.getIClass() == XED_ICLASS_AAD ||
          inst.getIClass() == XED_ICLASS_AAM)
        type = b.getI8Type();
      else if (inst.getIClass() == XED_ICLASS_RDMSR ||
               inst.getIClass() == XED_ICLASS_WRMSRNS ||
               inst.getIClass() == XED_ICLASS_URDMSR ||
               inst.getIClass() == XED_ICLASS_UWRMSR)
        type = b.getI32Type();
      else if (category == XED_CATEGORY_IO ||
               xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_FAR_XFER))
        type = b.getI16Type();
      uint64_t bits = xed_decoded_inst_get_immediate_is_signed(xed)
                          ? xed_decoded_inst_get_signed_immediate(xed)
                          : xed_decoded_inst_get_unsigned_immediate(xed);
      if (xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_IMPLICIT_ONE))
        bits = 1;
      inputs.emplace_back(b.getIntegerAttr(type, bits));
      continue;
    }
    if (kind == XED_OPERAND_PTR) {
      unsigned width = 8 * xed_decoded_inst_get_branch_displacement_width(xed);
      inputs.emplace_back(
          b.getIntegerAttr(b.getIntegerType(width),
                           xed_decoded_inst_get_branch_displacement(xed)));
      continue;
    }
    if (kind == XED_OPERAND_RELBR || kind == XED_OPERAND_ABSBR) {
      inputs.emplace_back(inst.getBranchTarget());
      continue;
    }

    // The final source of a conversion carries the data. Earlier
    // operands may supply a mask, bias or a second converted vector.
    auto elementKind = xed_decoded_inst_operand_element_type(xed, i);
    if (category == XED_CATEGORY_CONVERT && vectorLength) {
      if (xed_operand_written(operand))
        conversionResult = getFloatElementType(b, elementKind);
      if (xed_operand_read(operand))
        conversionSource = getFloatElementType(b, elementKind);
    }

    // A classification can write a mask and read only memory. In that case
    // the encoded vector length, not a physical register or broadcast size,
    // determines the number of result bits.
    if (maskDestination && !vectorType && vectorLength) {
      FloatType element = getFloatElementType(b, elementKind);
      if (element)
        vectorType = b.getVectorType(
            {scalar ? 1u : vectorLength / element.getWidth()}, element);
    }

    Storage storage;
    if (xed_operand_is_register(kind)) {
      auto reg = xed_decoded_inst_get_reg(xed, kind);
      // XED names RAX in both modes. Legacy PVALIDATE supplies only
      // the low dword of the guest virtual address.
      if (inst.getIClass() == XED_ICLASS_PVALIDATE && reg == XED_REG_RAX &&
          !inst.arch->is64Bit())
        reg = XED_REG_EAX;
      if (xed_decoded_inst_get_category(xed) == XED_CATEGORY_SETCC &&
          xed_decoded_inst_is_apx_zu(xed))
        reg = xed_get_largest_enclosing_register(reg);
      Value value = getInput(inst.arch, reg);
      if (!value)
        return emitError(inst.loc)
               << "cannot lift register " << StringRef(xed_reg_enum_t2str(reg));
      if (isStringOperation(xed) &&
          xed_get_largest_enclosing_register(reg) == XED_REG_RCX) {
        counter = value;
        continue;
      }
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
      // XED rejects odd register pairs. Four-register groups ignore
      // the low two bits of the encoded source register.
      bool pair =
          kind == XED_OPERAND_REG1 &&
          xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MULTISOURCE2);
      bool group =
          kind == XED_OPERAND_REG2 &&
          xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MULTISOURCE4);
      if (pair || group) {
        unsigned first = xed_reg_class(reg) == XED_REG_CLASS_XMM ? XED_REG_XMM0
                                                                 : XED_REG_ZMM0;
        unsigned count = pair ? 2 : 4;
        unsigned base = first + llvm::alignDown(reg - first, count);
        for (unsigned j = 0; j < count; ++j)
          inputs.emplace_back(
              getInput(inst.arch, static_cast<xed_reg_enum_t>(base + j)));
        continue;
      }
      switch (xed_reg_class(reg)) {
      case XED_REG_CLASS_SR:
        segment = value;
        segmentBase = getSegmentBase(inst.arch, reg);
        break;
      case XED_REG_CLASS_MASK:
        maskDestination = xed_operand_written(operand);
        // MULTIDEST2 names an aligned mask pair with a single ModRM
        // field. An odd register number still selects the same pair.
        if (maskDestination &&
            xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MULTIDEST2)) {
          unsigned base = (reg - XED_REG_K0) & ~1u;
          for (unsigned index : {base, base + 1})
            outputs.push_back(getInput(
                inst.arch, static_cast<xed_reg_enum_t>(XED_REG_K0 + index)));
          continue;
        }
        break;
      case XED_REG_CLASS_MMX:
      case XED_REG_CLASS_XMM:
      case XED_REG_CLASS_YMM:
      case XED_REG_CLASS_ZMM: {
        // Tile and Key Locker operands carry independent block layouts.
        // Neither uses the SIMD element type of the first register.
        if (category == XED_CATEGORY_AMX_TILE ||
            category == XED_CATEGORY_KEYLOCKER ||
            category == XED_CATEGORY_KEYLOCKER_WIDE)
          break;
        // Widening instructions and broadcasts read a narrower source.
        // The first vector operand determines the result shape.
        if (vectorType)
          break;
        // Packed FP6 occupies the low three quarters of its register.
        // Infer the lane count from the FP8 source that follows it.
        if (elementKind == XED_OPERAND_ELEMENT_TYPE_BFLOAT6 ||
            elementKind == XED_OPERAND_ELEMENT_TYPE_HFLOAT6)
          break;
        unsigned width = cast<IntegerType>(value.getType()).getWidth();
        unsigned bits = getElementWidth(xed, i);
        if (!bits || width % bits)
          return emitError(inst.loc)
                 << "invalid element width for " << inst.getIFormName();
        // XED describes all 3DNow operands as opaque MMX quadwords.
        // getElementWidth already handled the integer instructions.
        bool packedFloat = threeDNow && bits == 64;
        if (packedFloat)
          bits = 32;
        Type element = b.getIntegerType(bits);
        bool floatTransfer =
            indexed && (elementKind == XED_OPERAND_ELEMENT_TYPE_SINGLE ||
                        elementKind == XED_OPERAND_ELEMENT_TYPE_DOUBLE);
        if (elementKind == XED_OPERAND_ELEMENT_TYPE_BFLOAT16)
          element = b.getBF16Type();
        else if ((packedFloat || floatTransfer ||
                  xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_MXCSR)) &&
                 (bits == 16 || bits == 32 || bits == 64))
          element = FloatType::get(b.getContext(), bits);
        vectorType = b.getVectorType({scalar ? 1u : width / bits}, element);
        break;
      }
      default:
        break;
      }
      storage = value;
    } else if (kind == XED_OPERAND_MEM0 || kind == XED_OPERAND_MEM1 ||
               kind == XED_OPERAND_AGEN) {
      bool second = kind == XED_OPERAND_MEM1;
      auto &mem = second ? secondMemory : memory;
      if (failed(mem.decode(inst, second, kind == XED_OPERAND_AGEN)))
        return failure();
      if (x87) {
        switch (xed_decoded_inst_operand_element_type(xed, i)) {
        case XED_OPERAND_ELEMENT_TYPE_SINGLE:
          mem.elementType = b.getF32Type();
          break;
        case XED_OPERAND_ELEMENT_TYPE_DOUBLE:
          mem.elementType = b.getF64Type();
          break;
        case XED_OPERAND_ELEMENT_TYPE_LONGDOUBLE:
          mem.elementType = b.getF80Type();
          break;
        default:
          break;
        }
      }
      storage = &mem;
    } else {
      return emitError(inst.loc)
             << "cannot lift operand " << i << " of " << inst.getIFormName();
    }
    // XED marks the first GPR of all four LWP instructions as a write.
    // Only SLWPCB writes it. The others consume its original value.
    if (kind == XED_OPERAND_REG0 &&
        xed_decoded_inst_get_isa_set(xed) == XED_ISA_SET_LWP &&
        inst.getIClass() != XED_ICLASS_SLWPCB) {
      inputs.emplace_back(storage);
      continue;
    }
    if (xed_operand_read(operand))
      inputs.emplace_back(storage);
    if (xed_operand_written(operand))
      outputs.push_back(storage);
  }
  switch (inst.getIClass()) {
  case XED_ICLASS_VMMCALL:
    guestExit = xed_operand_values_has_rep_prefix(xed) ||
                xed_operand_values_has_repne_prefix(xed);
    break;
  case XED_ICLASS_VMSAVE: {
    // Unlike VMLOAD, XED omits the implicit address-size register.
    unsigned width = xed_operand_values_get_effective_address_width(xed);
    inputs.emplace_back(width == 64   ? inst.arch->rax
                        : width == 32 ? inst.arch->eax
                                      : inst.arch->ax);
    break;
  }
  case XED_ICLASS_MONITOR:
  case XED_ICLASS_MONITORX:
  case XED_ICLASS_UMONITOR:
  case XED_ICLASS_CLZERO: {
    // XED supplies an address register in place of MEM0. Retain
    // its address size and the segment override for normal address lowering.
    memory.base =
        getInput(inst.arch, xed_decoded_inst_get_reg(xed, XED_OPERAND_REG0));
    // MONITOR names RAX even when 67h selects a 32-bit offset.
    if (inst.getIClass() == XED_ICLASS_MONITOR && inst.arch->is64Bit() &&
        xed_operand_values_get_effective_address_width(xed) == 32)
      memory.base = inst.arch->eax;
    memory.offsetType = cast<IntegerType>(memory.base.getType());
    memory.displacement = 0;
    auto segment = xed_operand_values_segment_prefix(xed);
    memory.segmentBase = getSegmentBase(
        inst.arch, segment == XED_REG_INVALID ? XED_REG_DS : segment);
    break;
  }
  case XED_ICLASS_LGDT:
  case XED_ICLASS_LIDT:
    // A 16-bit operand-size override shortens only the loaded base.
    // Stores still transfer all 32 base bits outside long mode.
    shortDescriptorBase = xed_decoded_inst_get_operand_width(xed) == 16;
    break;
  case XED_ICLASS_FXSAVE:
  case XED_ICLASS_FXSAVE64:
  case XED_ICLASS_FXRSTOR:
  case XED_ICLASS_FXRSTOR64: {
    bool save = xed_decoded_inst_mem_written(xed, 0);
    for (unsigned i = 0; i < inst.arch->getNumVEXRegisters(); ++i) {
      auto reg = static_cast<xed_reg_enum_t>(XED_REG_XMM0 + i);
      Value slot = getInput(inst.arch, reg);
      if (save)
        inputs.emplace_back(Operands::Storage(slot));
      else
        outputs.push_back(slot);
    }
    break;
  }
  case XED_ICLASS_VZEROALL:
  case XED_ICLASS_VZEROUPPER:
    // XED lists no operands. Use the full register for writeback so that
    // upper bits beyond the VEX vector length are cleared as well.
    for (unsigned i = 0; i < inst.arch->getNumVEXRegisters(); ++i) {
      auto reg = static_cast<xed_reg_enum_t>(XED_REG_ZMM0 + i);
      outputs.push_back(getInput(inst.arch, reg));
      if (inst.getIClass() == XED_ICLASS_VZEROUPPER)
        inputs.emplace_back(
            getInput(inst.arch, static_cast<xed_reg_enum_t>(XED_REG_XMM0 + i)));
    }
    break;
  case XED_ICLASS_EXTRQ:
  case XED_ICLASS_INSERTQ:
  case XED_ICLASS_PTEST:
  case XED_ICLASS_VPTEST:
    // Bit fields and mask tests treat the register as one bit string.
    vectorType = {};
    break;
  case XED_ICLASS_PUSH:
  case XED_ICLASS_SYSEXIT:
  case XED_ICLASS_RET_FAR:
  case XED_ICLASS_IRET:
  case XED_ICLASS_IRETD:
  case XED_ICLASS_IRETQ:
  case XED_ICLASS_PUSHF:
  case XED_ICLASS_PUSHFD:
  case XED_ICLASS_PUSHFQ:
  case XED_ICLASS_POPF:
  case XED_ICLASS_POPFD:
  case XED_ICLASS_POPFQ:
  case XED_ICLASS_PUSHP:
  case XED_ICLASS_PUSH2:
  case XED_ICLASS_PUSH2P:
  case XED_ICLASS_PUSHA:
  case XED_ICLASS_PUSHAD:
  case XED_ICLASS_POPA:
  case XED_ICLASS_POPAD:
  case XED_ICLASS_POP:
  case XED_ICLASS_POPP:
  case XED_ICLASS_POP2:
  case XED_ICLASS_POP2P:
  case XED_ICLASS_ENTER:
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
        getInput(inst.arch, xed_decoded_inst_get_reg(xed, XED_OPERAND_REG0));
    if (!counter)
      return emitError(inst.loc, "missing loop counter");
    break;
  // MASKMOV uses a suppressed memory operand based on (E)DI or RDI.
  case XED_ICLASS_MASKMOVQ:
  case XED_ICLASS_MASKMOVDQU:
  case XED_ICLASS_VMASKMOVDQU:
    if (failed(memory.decode(inst, 0, /*addressOnly=*/false)))
      return failure();
    outputs.push_back(&memory);
    break;
  default:
    break;
  }
  // Scalar VEX and EVEX operations copy the high XMM lanes from the first
  // source. In legacy arithmetic and FMA3 this is the old destination.
  if (scalar && vectorType && inputs.size() >= 2 &&
      xed_decoded_inst_get_category(xed) != XED_CATEGORY_FMA4) {
    // FIXUP also reads its destination for response zero, but copies
    // upper lanes from the first source encoded in EVEX.vvvv.
    bool fixup = inst.getIClass() == XED_ICLASS_VFIXUPIMMSS ||
                 inst.getIClass() == XED_ICLASS_VFIXUPIMMSD;
    if (auto *source = std::get_if<Storage>(&inputs[fixup ? 1 : 0]))
      upperSource = dyn_cast<Value>(*source);
  }
  if (memory.elementType && indexed) {
    // Both vectors have the same number of active lanes. The wider of
    // an index and a data element determines how many fit in VL bits.
    unsigned indexBits =
        xed_decoded_inst_get_attribute(xed, XED_ATTRIBUTE_DWORD_INDICES) ? 32
                                                                         : 64;
    unsigned dataBits = cast<IntegerType>(memory.elementType).getWidth();
    unsigned lanes = vectorLength / std::max(indexBits, dataBits);
    memory.indexType = b.getVectorType({lanes}, b.getIntegerType(indexBits));
    // A sparse prefetch has no data register. Its memory element size
    // still determines how many indices and mask bits take part.
    if (vectorType)
      memory.elementType = vectorType.getElementType();
    vectorType = b.getVectorType({lanes}, memory.elementType);
  } else if (vectorType && memory.elementType) {
    broadcast = xed_decoded_inst_is_broadcast(xed);
    // A writemask need not suppress reads of inactive source elements.
    memory.masked = mask && xed_decoded_inst_get_attribute(
                                xed, XED_ATTRIBUTE_MEMORY_FAULT_SUPPRESSION);
    setVectorMemoryType(b);
  }
  return success();
}

void X86::Operands::setVectorMemoryType(Builder &b) {
  if (!memory.elementType)
    return;
  if (broadcast) {
    memory.elementType = vectorType.getElementType();
    if (memory.masked)
      memory.elementType = b.getVectorType({1}, memory.elementType);
  } else if (haveSameBitWidth(memory.elementType, vectorType))
    memory.elementType = vectorType;
}

LogicalResult
X86::Operands::MemoryOperand::decode(const DecodedInstruction &inst,
                                     unsigned number, bool addressOnly) {
  Builder b(inst.loc.getContext());
  const auto *xed = &inst.xed;
  offsetType =
      b.getIntegerType(xed_decoded_inst_get_memop_address_width(xed, number));
  if (!addressOnly) {
    unsigned size = xed_decoded_inst_get_memory_operand_length(xed, number);
    // A tile SIB encodes a row stride. TILECFG sets the number of bytes
    // accessed dynamically, so form a byte reference for each active lane.
    if (xed_decoded_inst_get_category(xed) == XED_CATEGORY_AMX_TILE &&
        xed_decoded_inst_get_attribute(xed,
                                       XED_ATTRIBUTE_SPECIAL_AGEN_REQUIRED))
      size = 1;
    if (!size)
      return emitError(inst.loc)
             << "unknown memory operand size for " << inst.getIFormName();
    elementType = b.getIntegerType(8 * size);
    segmentBase =
        getSegmentBase(inst.arch, xed_decoded_inst_get_seg_reg(xed, number));
  }
  displacement = xed_decoded_inst_get_memory_displacement(xed, number);
  scale = xed_decoded_inst_get_scale(xed, number);
  auto baseReg = xed_decoded_inst_get_base_reg(xed, number);
  // POP computes an SP-relative destination after increasing SP. Fold
  // the adjustment into the offset before address-size wrapping.
  if ((inst.getIClass() == XED_ICLASS_POP ||
       inst.getIClass() == XED_ICLASS_POPP) &&
      (baseReg == XED_REG_RSP || baseReg == XED_REG_ESP))
    displacement += xed_decoded_inst_get_operand_width(xed) / 8;
  ripRelative = baseReg == XED_REG_RIP;
  if (baseReg == XED_REG_RIP || baseReg == XED_REG_EIP)
    displacement += inst.loc.getOffset() + inst.loc.getLength();
  else if (baseReg != XED_REG_INVALID) {
    base = getInput(inst.arch, baseReg);
    if (!base)
      return emitError(inst.loc) << "cannot lift address base "
                                 << StringRef(xed_reg_enum_t2str(baseReg));
  }
  auto indexReg = xed_decoded_inst_get_index_reg(xed, number);
  if (indexReg != XED_REG_INVALID) {
    index = getInput(inst.arch, indexReg);
    if (!index)
      return emitError(inst.loc) << "cannot lift address index "
                                 << StringRef(xed_reg_enum_t2str(indexReg));
  }
  return success();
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
  else if (isa<x86::AFAttr>(flag))
    test = b.getAttr<x86::AuxiliaryCarryAttr>();
  else
    test = b.getAttr<x86::ParityAttr>();
  return cast<FlagsInterface>(producer).materializeCondition(b, test);
}

static Value applyConditionalShift(OpBuilder &builder, Instruction *shift,
                                   Attribute flag, Value previous) {
  ImplicitLocOpBuilder b(shift->getLoc(), builder);
  Value count = shift->getOperand(shift->getNumOperands() - 1);
  auto type = cast<IntegerType>(count.getType());
  Value value = x86::getShiftFlag(b, shift, flag);
  if (isa<x86::OFAttr>(flag)) {
    Value one = b.eq(count, b.constant(type, 1));
    value = b.select(one, value, b.unknown(b.getI1Type()));
  } else if (isa<x86::CFAttr>(flag) && isa<Shl, LShr>(shift) &&
             type.getWidth() < 32) {
    Value inRange = b.ult(count, b.constant(type, type.getWidth()));
    value = b.select(inRange, value, b.unknown(b.getI1Type()));
  } else if (type.getWidth() == 16 && x86::isDoubleShift(shift)) {
    Value outOfRange = b.ult(b.constant(type, 16), count);
    value = b.select(outOfRange, b.unknown(b.getI1Type()), value);
  }
  return b.select(b.eq(count, b.constant(type, 0)), previous, value);
}

FailureOr<Value>
X86::InstructionStream::getCondition(OpBuilder &b,
                                     FlagConditionAttrInterface predicate) {
  if (!predicate || predicate.getContext() != arch.getContext() ||
      b.getContext() != arch.getContext())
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
        incoming = b.load(arch.rflags);
      bits[flag] = x86::extractFlag(b, incoming, flag);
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
  auto result = x86::buildCondition(
      b, predicate, [&](Attribute flag) { return bits.lookup(flag); });
  if (succeeded(result))
    conditions[predicate] = *result;
  return result;
}
