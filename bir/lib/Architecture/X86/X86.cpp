//===- X86.cpp - X86 architecture -----------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "llvm/Support/Threading.h"

#define GET_ATTRDEF_CLASSES
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::X86)

static xed_machine_mode_enum_t getMachineMode(x86::Mode mode) {
  switch (mode) {
  case x86::Mode::Real16:
    return XED_MACHINE_MODE_REAL_16;
  case x86::Mode::Real32:
    return XED_MACHINE_MODE_REAL_32;
  case x86::Mode::Legacy16:
    return XED_MACHINE_MODE_LEGACY_16;
  case x86::Mode::Legacy32:
    return XED_MACHINE_MODE_LEGACY_32;
  case x86::Mode::Compat16:
    return XED_MACHINE_MODE_LONG_COMPAT_16;
  case x86::Mode::Compat32:
    return XED_MACHINE_MODE_LONG_COMPAT_32;
  case x86::Mode::Long64:
    return XED_MACHINE_MODE_LONG_64;
  }
  llvm_unreachable("unknown X86 mode");
}

X86::X86(BIRContext *context, x86::Mode mode)
    : Architecture("x86", context, TypeID::get<X86>()),
      allFlags(x86::AllFlagsAttr::get(context)), mode(mode) {
  static llvm::once_flag init;
  llvm::call_once(init, xed_tables_init);

  auto width = XED_ADDRESS_WIDTH_32b;
  if (mode == x86::Mode::Long64)
    width = XED_ADDRESS_WIDTH_64b;
  else if (mode == x86::Mode::Legacy16 || mode == x86::Mode::Real16 ||
           mode == x86::Mode::Compat16)
    width = XED_ADDRESS_WIDTH_16b;
  xed_state_init2(&state, getMachineMode(mode), width);

#define X86_VALUE(name, width)                                                 \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"
}

FailureOr<X86::DecodedInstruction>
X86::decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view) const {
  xed_decoded_inst_t inst;
  xed_decoded_inst_zero_set_mode(&inst, &state);
  bytes = bytes.take_front(XED_MAX_INSTRUCTION_BYTES);
  auto error = bytes.empty() ? XED_ERROR_BUFFER_TOO_SHORT
                             : xed_decode(&inst, bytes.data(), bytes.size());
  if (error != XED_ERROR_NONE) {
    auto loc = ByteRangeLoc::get(getContext(), address, bytes.size(), view);
    emitError(loc) << "cannot decode X86 instruction: "
                   << xed_error_enum_t2str(error);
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
  return DecodedInstruction{loc, data, inst};
}

StringRef X86::DecodedInstruction::getMnemonic() const {
  return xed_iclass_enum_t2str(xed_decoded_inst_get_iclass(&xed));
}

std::string X86::DecodedInstruction::getText() const {
  char text[512];
  if (!xed_format_context(XED_SYNTAX_INTEL, &xed, text, sizeof(text),
                          loc.getOffset(), nullptr, nullptr))
    return getMnemonic().str();
  return text;
}

ControlFlow X86::DecodedInstruction::getControlFlow() const {
  std::optional<uint64_t> target;
  if (xed_decoded_inst_get_branch_displacement_width(&xed)) {
    uint64_t next = loc.getOffset() + loc.getLength();
    target = next + xed_decoded_inst_get_branch_displacement(&xed);
  }
  switch (xed_decoded_inst_get_category(&xed)) {
  case XED_CATEGORY_COND_BR:
    return ControlFlow::getConditionalJump(target);
  case XED_CATEGORY_UNCOND_BR:
    return ControlFlow::getJump(target);
  case XED_CATEGORY_CALL:
    return ControlFlow::getCall(target);
  case XED_CATEGORY_RET:
    return ControlFlow::getReturn();
  case XED_CATEGORY_INTERRUPT:
    return ControlFlow::getTrap();
  default:
    return ControlFlow::getFallThrough();
  }
}

bool x86::AllFlagsAttr::supportsProducer(Instruction *producer) const {
  if (!producer || !isa<Add, Sub>(producer) || producer->getNumResults() != 1)
    return false;
  auto type =
      dyn_cast_if_present<IntegerType>(producer->getResult(0).getType());
  if (!type)
    return false;
  unsigned width = type.getWidth();
  return width == 8 || width == 16 || width == 32 || width == 64;
}

FailureOr<Value> x86::AllFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!producer || !condition || builder.getContext() != getContext() ||
      producer->getContext() != getContext() ||
      condition.getContext() != getContext() ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return failure();

  Location loc = producer->getLoc();
  if (auto sub = dyn_cast<Sub>(producer)) {
    if (sub.getFlagsAttr() != *this)
      return failure();
    // CMP and SUB compare the original operands even if the difference wraps.
    Value lhs = sub.getLhs(), rhs = sub.getRhs();
    if (isa<EqualAttr>(condition))
      return Eq::create(builder, loc, lhs, rhs).getResult();
    if (isa<LessAttr>(condition))
      return SLt::create(builder, loc, lhs, rhs).getResult();
    if (isa<BelowAttr>(condition))
      return ULt::create(builder, loc, lhs, rhs).getResult();
    return failure();
  }

  auto add = dyn_cast<Add>(producer);
  if (!add || add.getFlagsAttr() != *this)
    return failure();
  Value sum = add.getResult();
  if (isa<EqualAttr>(condition)) {
    Value zero = Constant::create(builder, loc, sum.getType(), 0);
    return Eq::create(builder, loc, sum, zero).getResult();
  }
  // An unsigned addition carried if the sum wrapped below either operand.
  if (isa<BelowAttr>(condition))
    return ULt::create(builder, loc, sum, add.getLhs()).getResult();
  return failure();
}
