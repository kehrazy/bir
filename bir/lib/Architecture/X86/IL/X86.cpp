//===- X86.cpp - X86 instructions and flag semantics ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/IL/X86.h"
#include "X86Flags.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/Verifier.h"
#include <optional>

#define GET_ATTRDEF_CLASSES
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"

namespace bir::x86 {
/// The operand count determines the result count. Every AES block
/// has the same width, including for a 256-bit key.
static ParseResult
parseAESBlocks(OpAsmParser &parser,
               llvm::SmallVectorImpl<OpAsmParser::UnresolvedOperand> &blocks,
               llvm::SmallVectorImpl<Type> &types) {
  if (parser.parseOperandList(blocks))
    return failure();
  types.assign(blocks.size(), parser.getBuilder().getIntegerType(128));
  return success();
}

template <typename TypeRange>
static void printAESBlocks(OpAsmPrinter &printer, Instruction *,
                           OperandRange blocks, TypeRange) {
  printer.printOperands(blocks, /*printType=*/false);
}
} // namespace bir::x86

#define GET_OP_CLASSES
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"

using namespace bir;

static std::optional<uint64_t> getConstantBits(Value value) {
  if (auto cst = value.getOwner<Constant>())
    return cast<IntegerAttr>(cst.getValue()).getValue().getZExtValue();
  return std::nullopt;
}

static std::optional<uint64_t> getFarTarget(Value selector, Value offset,
                                            bool realMode) {
  if (!realMode)
    return std::nullopt;
  auto segment = getConstantBits(selector);
  auto ip = getConstantBits(offset);
  if (!segment || !ip)
    return std::nullopt;
  return static_cast<uint32_t>((*segment << 4) + *ip);
}

ControlFlow x86::EnterEnclave::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::ResumeEnclave::getControlFlow() {
  return ControlFlow::getJump();
}

ControlFlow x86::ExitEnclave::getControlFlow() {
  return ControlFlow::getJump(getConstantBits(getTarget()));
}

ControlFlow x86::CallSEAM::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::InterceptSEAMCall::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::ReturnFromSEAM::getControlFlow() {
  return ControlFlow::getReturn();
}

ControlFlow x86::TDCall::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::EnterAC::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::MeasuredLaunch::getControlFlow() {
  return ControlFlow::getJump();
}

ControlFlow x86::Halt::getControlFlow() {
  return ControlFlow::getFallThrough();
}

ControlFlow x86::BeginTransaction::getControlFlow() {
  return ControlFlow::getConditionalJump(getConstantBits(getFallback()));
}

ControlFlow x86::AbortTransaction::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::SuspendTracking::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::ResumeTracking::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::EndTransaction::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::RunGuest::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::SVMCall::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::SwitchEPT::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::EnterGuest::getControlFlow() {
  return ControlFlow::getConditionalJump(std::nullopt);
}

ControlFlow x86::CallMonitor::getControlFlow() {
  return ControlFlow::getCall(std::nullopt);
}

ControlFlow x86::FarCall::getControlFlow() {
  return ControlFlow::getCall(
      getFarTarget(getSelector(), getOffset(), getRealMode()));
}

ControlFlow x86::FarJump::getControlFlow() {
  return ControlFlow::getJump(
      getFarTarget(getSelector(), getOffset(), getRealMode()));
}

static LogicalResult verifyComponentLayout(Instruction *op, Value layout,
                                           Value selected) {
  auto bits = getConstantBits(layout);
  if (!bits || !*bits)
    return success();
  constexpr uint64_t compact = uint64_t{1} << 63;
  if (!(*bits & compact))
    return op->emitOpError("expected a zero layout or bit 63 set");
  if (auto mask = getConstantBits(selected);
      mask && (*mask & ~(*bits & ~compact)))
    return op->emitOpError("selected component missing from compact layout");
  return success();
}

LogicalResult x86::SaveComponents::verify() {
  return verifyComponentLayout(*this, getLayout(), getSelected());
}

LogicalResult x86::RestoreComponents::verify() {
  auto loaded = getConstantBits(getLoaded());
  auto initialized = getConstantBits(getInitialized());
  if (loaded && initialized && (*loaded & *initialized))
    return emitOpError("cannot load and initialize the same component");
  return verifyComponentLayout(*this, getLayout(), getLoaded());
}

LogicalResult x86::CPUID::verify() {
  if (!getSignature())
    return success();
  auto msr = getSignature().getOwner<MSR>();
  if (!msr || getConstantBits(msr.getIndex()) != biosSignID)
    return emitOpError(
        "expected IA32_BIOS_SIGN_ID as the signature destination");
  return success();
}

LogicalResult x86::Port::verify() {
  Type element = cast<RefType>(getResult().getType()).getElementType();
  if (auto integer = dyn_cast<IntegerType>(element))
    if (llvm::is_contained({8u, 16u, 32u}, integer.getWidth()))
      return success();
  return emitOpError("expected a reference to i8, i16 or i32");
}

Attribute x86::FlagsAttr::parse(AsmParser &parser, Type type) {
  auto parseFlags =
      [&](StringRef name,
          llvm::SmallVectorImpl<Attribute> &flags) -> ParseResult {
    if (failed(parser.parseKeyword(name)) || failed(parser.parseEqual()) ||
        failed(parser.parseLSquare()))
      return failure();
    if (succeeded(parser.parseOptionalRSquare()))
      return success();
    do {
      Attribute flag;
      if (failed(parser.parseAttribute(flag)))
        return failure();
      flags.push_back(flag);
    } while (succeeded(parser.parseOptionalComma()));
    return parser.parseRSquare();
  };
  SmallVector<Attribute> read, written, undefined;
  if (failed(parser.parseLess()) || failed(parseFlags("read", read)) ||
      failed(parser.parseComma()) || failed(parseFlags("written", written)) ||
      failed(parser.parseComma()) || failed(parseFlags("undefined", undefined)))
    return {};
  bool conditional = succeeded(parser.parseOptionalComma());
  if ((conditional && failed(parser.parseKeyword("conditional"))) ||
      failed(parser.parseGreater()))
    return {};
  return get(parser.getContext(), read, written, undefined, conditional);
}

void x86::FlagsAttr::print(AsmPrinter &printer) const {
  printer << "<read = [";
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
      !isa<Add, Sub, AddCarry, SubBorrow, Shl, LShr, AShr, FShl, FShr, And, Or,
           Xor, CtPop, CountLeadingZeros, CountTrailingZeros, MulSIExtended,
           MulUIExtended>(producer))
    return false;
  bool product = isa<MulSIExtended, MulUIExtended>(producer);
  if (producer->getNumResults() != (product ? 2u : 1u))
    return false;
  if (product && !llvm::all_of(getWrittenFlags(), [&](Attribute flag) {
        return isa<CFAttr, OFAttr>(flag) ||
               llvm::is_contained(getUndefinedFlags(), flag);
      }))
    return false;
  auto type =
      dyn_cast_if_present<IntegerType>(producer->getResult(0).getType());
  if (!type)
    return false;
  unsigned width = type.getWidth();
  // CMPXCHG16B compares the entire register pair but only updates ZF.
  if (width == 128)
    return isa<Sub>(producer) && getReadFlags().empty() &&
           getWrittenFlags().size() == 1 &&
           isa<ZFAttr>(getWrittenFlags().front()) &&
           getUndefinedFlags().empty() && !isConditional();
  if (isa<FShl, FShr>(producer) &&
      llvm::is_contained(getReadFlags(), CFAttr::get(getContext())))
    return width == 9 || width == 17 || width == 33 || width == 65;
  return width == 8 || width == 16 || width == 32 || width == 64;
}

/// Combine only the flag bits required by the requested condition code.
FailureOr<Value>
x86::buildCondition(OpBuilder &b, Attribute condition,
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
  else if (isa<AuxiliaryCarryAttr>(condition))
    bit = read(b.getAttr<AFAttr>());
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

/// Double shifts update ZF even when the source and destination coincide.
/// Rotates use the same operations but only update CF and OF.
bool x86::isDoubleShift(Instruction *shift) {
  return isa<FShl, FShr>(shift) &&
         llvm::is_contained(cast<FlagsInterface>(shift).getWrittenFlags(),
                            ZFAttr::get(shift->getContext()));
}

/// A word-sized SHLD or SHRD masks its count to five bits. Unlike an LLVM
/// funnel shift, a count of 16 copies the source and larger counts leave
/// the result undefined. Apply this rule to both writeback and lazy flags.
Value x86::getDoubleShiftResult(OpBuilder &b, Instruction *shift) {
  Value result = shift->getResult(0);
  if (result.getType() != b.getI16Type())
    return result;
  Value count = shift->getOperand(2);
  if (auto imm = count.getOwner<Constant>())
    if (cast<IntegerAttr>(imm.getValue()).getValue().ult(16))
      return result;
  Value source = shift->getOperand(isa<FShl>(shift) ? 1 : 0);
  Value width = b.constant(b.getI16Type(), 16);
  Value full = b.select(b.eq(count, width), source, b.unknown(b.getI16Type()));
  return b.select(b.ult(count, width), result, full);
}

Value x86::getShiftFlag(OpBuilder &b, Instruction *shift, Attribute flag) {
  // Shifts leave AF undefined for every nonzero count. The stream
  // selects the previous value when the effective count is zero.
  if (isa<AFAttr>(flag))
    return b.unknown(b.getI1Type());
  Value input = shift->getOperand(isa<FShr>(shift) ? 1 : 0);
  Value count = shift->getOperand(shift->getNumOperands() - 1);
  Value result = shift->getResult(0);
  auto type = cast<IntegerType>(input.getType());
  auto sign = [&](Value x) -> Value { return b.slt(x, b.constant(type, 0)); };
  if (isDoubleShift(shift)) {
    if (!isa<CFAttr>(flag))
      result = getDoubleShiftResult(b, shift);
  } else if (isa<FShl, FShr>(shift)) {
    // RCL and RCR rotate the carry together with the data. In that case
    // the sign bit of the architectural result lies one bit below CF.
    bool throughCarry = type.getWidth() % 2;
    if (isa<CFAttr>(flag)) {
      if (throughCarry || isa<FShr>(shift))
        return sign(result);
      return b.trunc(b.getI1Type(), result);
    }
    Value changed = b.bitXor(input, result);
    if (throughCarry)
      changed = b.shl(changed, b.constant(type, 1));
    return sign(changed);
  }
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
  if (isa<Shl, FShl>(shift))
    return sign(b.shl(input, previous));
  Value bits = isa<LShr, FShr>(shift) ? Value(b.lshr(input, previous))
                                      : Value(b.ashr(input, previous));
  return b.trunc(b.getI1Type(), bits);
}

/// A producer must determine every flag used by the condition.
static bool canMaterialize(FlagWriteAttrInterface flags, OpBuilder &builder,
                           Instruction *producer, Attribute condition) {
  auto *ctx = flags.getContext();
  if (!producer || !condition || builder.getContext() != ctx ||
      producer->getContext() != ctx || condition.getContext() != ctx ||
      flags.isConditional() || !flags.supportsProducer(producer) ||
      failed(verify(producer, /*verifyRecursively=*/false)))
    return false;

  auto effects = dyn_cast<FlagsInterface>(producer);
  auto predicate = dyn_cast<FlagConditionAttrInterface>(condition);
  if (!effects || effects.getFlagsAttr() != flags || !predicate)
    return false;
  for (Attribute flag : predicate.getFlagEffects().getReadFlags())
    if (!llvm::is_contained(flags.getWrittenFlags(), flag) ||
        llvm::is_contained(flags.getUndefinedFlags(), flag))
      return false;
  return true;
}

Value x86::extractFlag(OpBuilder &b, Value bits, Attribute flag) {
  unsigned shift = FlagsAttr::getRFlagsBit(flag);
  if (shift)
    bits = b.lshr(bits, b.constant(bits.getType(), shift));
  return b.trunc(b.getI1Type(), bits);
}

/// Explicit flag transfers copy the corresponding result bits. In
/// particular, the logical operation used to assemble RFLAGS does not
/// compute arithmetic flags from the sign, parity or zero-ness of the word.
static FailureOr<Value> materializeFlagBits(FlagWriteAttrInterface flags,
                                            OpBuilder &builder,
                                            Instruction *producer,
                                            Attribute condition,
                                            unsigned result = 0) {
  if (!canMaterialize(flags, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  return x86::buildCondition(b, condition, [&](Attribute flag) {
    return x86::extractFlag(b, producer->getResult(result), flag);
  });
}

LogicalResult x86::CryptWithHandle::verify() {
  if (getBlocks().size() != 1 && getBlocks().size() != 8)
    return emitOpError("expected one or eight AES blocks");
  return success();
}

bool x86::HandleFlagsAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<CryptWithHandle>(producer);
}

FailureOr<Value> x86::HandleFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<ZFAttr>(flag))
      return cast<CryptWithHandle>(producer).getRejected();
    return b.constant(b.getI1Type(), 0);
  });
}

bool x86::RMPFlagsAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<SplitPage, UpdatePage, AdjustPage>(producer);
}

FailureOr<Value> x86::RMPFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition, 1);
}

bool x86::ValidationFlagsAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<ValidatePage>(producer);
}

FailureOr<Value> x86::ValidationFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition, 1);
}

bool x86::VMXStatusAttr::supportsProducer(Instruction *producer) const {
  auto effects = dyn_cast_if_present<FlagsInterface>(producer);
  return effects && effects.getFlagsAttr() == *this &&
         producer->getNumResults() &&
         producer->getResult(0).getType() == IntegerType::get(getContext(), 2);
}

FailureOr<Value> x86::VMXStatusAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value status = producer->getResult(0);
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<CFAttr>(flag))
      return b.trunc(b.getI1Type(), status);
    if (isa<ZFAttr>(flag))
      return b.trunc(b.getI1Type(),
                     b.lshr(status, b.constant(b.getI2Type(), 1)));
    return b.constant(b.getI1Type(), 0);
  });
}

bool x86::RandomFlagsAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<RDRAND, RDSEED>(producer);
}

FailureOr<Value> x86::RandomFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<CFAttr>(flag))
      return producer->getResult(1);
    return b.constant(b.getI1Type(), 0);
  });
}

static bool isFlagWord(Instruction *producer) {
  return producer && producer->getNumResults() == 1 &&
         producer->getResult(0).getType() ==
             IntegerType::get(producer->getContext(), 64);
}

bool x86::ASCIIAdjustAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<Or>(producer) && producer->getNumResults() == 1 &&
         producer->getResult(0).getType() == IntegerType::get(getContext(), 1);
}

FailureOr<Value> x86::ASCIIAdjustAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  return buildCondition(builder, condition,
                        [&](Attribute) { return producer->getResult(0); });
}

bool x86::DecimalAdjustAttr::supportsProducer(Instruction *producer) const {
  return producer && isa<Add, Sub>(producer) &&
         producer->getNumResults() == 1 &&
         producer->getResult(0).getType() == IntegerType::get(getContext(), 8);
}

FailureOr<Value> x86::DecimalAdjustAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value input = producer->getOperand(0), correction = producer->getOperand(1);
  Value result = producer->getResult(0);
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<SFAttr>(flag))
      return b.slt(result, b.constant(b.getI8Type(), 0));
    if (isa<ZFAttr>(flag))
      return b.eq(result, b.constant(b.getI8Type(), 0));
    if (isa<PFAttr>(flag))
      return getParity(b, result);
    Value shift = b.constant(b.getI8Type(), isa<AFAttr>(flag) ? 1 : 5);
    Value adjusted = b.trunc(b.getI1Type(), b.lshr(correction, shift));
    if (isa<CFAttr>(flag) && isa<Sub>(producer))
      return b.bitOr(adjusted, b.ult(input, correction));
    return adjusted;
  });
}

bool x86::ZeroBitAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<And, Or>(producer);
}

FailureOr<Value> x86::ZeroBitAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

bool x86::CarryBitAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<And, Or>(producer);
}

bool x86::ComplementCarryAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<Xor>(producer);
}

bool x86::StatusBitsAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<Or>(producer);
}

FailureOr<Value> x86::CarryBitAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

FailureOr<Value> x86::ComplementCarryAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

FailureOr<Value> x86::StatusBitsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

bool x86::ArithmeticBitsAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<Or>(producer);
}

FailureOr<Value> x86::ArithmeticBitsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

FlagWriteAttrInterface x86::getPoppedFlags(BIRContext *ctx, unsigned width) {
  if (width == 16)
    return PopFlags16Attr::get(ctx);
  return PopFlagsAttr::get(ctx);
}

bool x86::PopFlags16Attr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<Or>(producer);
}

FailureOr<Value> x86::PopFlags16Attr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

bool x86::PopFlagsAttr::supportsProducer(Instruction *producer) const {
  return isFlagWord(producer) && isa<Or>(producer);
}

FailureOr<Value> x86::PopFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  return materializeFlagBits(*this, builder, producer, condition);
}

static bool isScalarCompare(Instruction *producer) {
  return llvm::isa_and_present<Lt>(producer) &&
         producer->getNumOperands() == 2 &&
         isa<FloatType>(producer->getOperand(0).getType());
}

bool x86::CompareFlagsAttr::supportsProducer(Instruction *producer) const {
  return isScalarCompare(producer);
}

bool x86::EnhancedCompareFlagsAttr::supportsProducer(
    Instruction *producer) const {
  return isScalarCompare(producer);
}

/// Ordered comparisons are false for NaNs, including a comparison with
/// the same input. Construct the unordered test only for flags that use it.
static FailureOr<Value> materializeFloatCompare(FlagWriteAttrInterface flags,
                                                OpBuilder &builder,
                                                Instruction *producer,
                                                Attribute condition) {
  using namespace x86;
  if (!canMaterialize(flags, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value lhs = producer->getOperand(0), rhs = producer->getOperand(1);
  bool enhanced = isa<EnhancedCompareFlagsAttr>(flags);
  if (enhanced && isa<LessAttr>(condition))
    return producer->getResult(0);
  if (enhanced && isa<GreaterAttr>(condition))
    return b.lt(rhs, lhs).getResult();
  Value unordered;
  auto isUnordered = [&] {
    if (!unordered) {
      Value ordered = b.bitAnd(b.eq(lhs, lhs), b.eq(rhs, rhs));
      unordered = b.bitXor(ordered, b.constant(b.getI1Type(), 1));
    }
    return unordered;
  };
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<PFAttr>(flag))
      return isUnordered();
    if (isa<CFAttr>(flag))
      return b.bitOr(producer->getResult(0), isUnordered());
    if (isa<ZFAttr>(flag) && enhanced)
      return b.eq(lhs, rhs);
    if (isa<ZFAttr>(flag) || (enhanced && isa<SFAttr>(flag)))
      return b.bitOr(b.eq(lhs, rhs), isUnordered());
    if (enhanced && isa<OFAttr>(flag))
      return b.bitXor(b.lt(rhs, lhs), b.constant(b.getI1Type(), 1));
    return b.constant(b.getI1Type(), 0);
  });
}

FailureOr<Value>
x86::CompareFlagsAttr::materializeCondition(OpBuilder &b, Instruction *producer,
                                            Attribute condition) const {
  return materializeFloatCompare(*this, b, producer, condition);
}

FailureOr<Value> x86::EnhancedCompareFlagsAttr::materializeCondition(
    OpBuilder &b, Instruction *producer, Attribute condition) const {
  return materializeFloatCompare(*this, b, producer, condition);
}

bool x86::BitTestFlagsAttr::supportsProducer(Instruction *producer) const {
  if (!llvm::isa_and_present<And, Or, Xor>(producer) ||
      producer->getNumResults() != 1)
    return false;
  auto type =
      dyn_cast_if_present<IntegerType>(producer->getResult(0).getType());
  return type && (type.getWidth() == 16 || type.getWidth() == 32 ||
                  type.getWidth() == 64);
}

FailureOr<Value> x86::BitTestFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value bit = producer->getResult(0);
  if (!isa<And>(producer))
    bit = b.bitAnd(producer->getOperand(0), producer->getOperand(1));
  return buildCondition(b, condition, [&](Attribute) {
    return b.ult(b.constant(bit.getType(), 0), bit).getResult();
  });
}

bool x86::MaskTestFlagsAttr::supportsProducer(Instruction *producer) const {
  return llvm::isa_and_present<And, Or>(producer) &&
         producer->getNumResults() == 1 &&
         isa<IntegerType>(producer->getResult(0).getType());
}

FailureOr<Value> x86::MaskTestFlagsAttr::materializeCondition(
    OpBuilder &builder, Instruction *producer, Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();
  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value result = producer->getResult(0);
  Type type = result.getType();
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<ZFAttr>(flag))
      return b.eq(result, b.constant(type, 0));
    if (!isa<CFAttr>(flag))
      return b.constant(b.getI1Type(), 0);
    if (isa<Or>(producer))
      return b.eq(result, b.constant(type, -1));
    // The intersection equals the second operand iff it is a subset.
    return b.eq(result, producer->getOperand(1));
  });
}

FailureOr<Value>
x86::FlagsAttr::materializeCondition(OpBuilder &builder, Instruction *producer,
                                     Attribute condition) const {
  if (!canMaterialize(*this, builder, producer, condition))
    return failure();

  ImplicitLocOpBuilder b(producer->getLoc(), builder);
  Value result = producer->getResult(0);
  Type type = result.getType();
  Value lhs = producer->getOperand(0);
  if (isa<MulSIExtended, MulUIExtended>(producer)) {
    // Both CF and OF indicate loss of significant bits in the low half.
    // Signed products fit when the high half repeats the low half's sign.
    Value high = producer->getResult(1);
    Value expected = b.constant(type, 0);
    if (isa<MulSIExtended>(producer))
      expected = b.ashr(
          result, b.constant(type, cast<IntegerType>(type).getWidth() - 1));
    Value overflow =
        b.bitXor(b.eq(high, expected), b.constant(b.getI1Type(), 1));
    return buildCondition(b, condition, [&](Attribute) { return overflow; });
  }
  if (isa<Shl, LShr, AShr, FShl, FShr>(producer))
    return buildCondition(b, condition, [&](Attribute flag) {
      return getShiftFlag(b, producer, flag);
    });
  if (isa<CtPop, CountLeadingZeros, CountTrailingZeros>(producer)) {
    // BSF and BSR leave CF undefined and test their input for zero.
    // TZCNT and LZCNT report that test in CF and test the count in ZF.
    bool scan = llvm::is_contained(getUndefinedFlags(), b.getAttr<CFAttr>());
    return buildCondition(b, condition, [&](Attribute flag) -> Value {
      if (isa<ZFAttr>(flag))
        return b.eq(scan ? lhs : result, b.constant(type, 0));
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
    if (isa<EqualAttr>(condition))
      return b.eq(lhs, rhs).getResult();
    if (isa<NotEqualAttr>(condition))
      return b.bitXor(b.eq(lhs, rhs), b.constant(b.getI1Type(), 1)).getResult();
    if (isa<BelowAttr>(condition))
      return b.ult(lhs, rhs).getResult();
    if (isa<AboveEqualAttr>(condition))
      return b.bitXor(b.ult(lhs, rhs), b.constant(b.getI1Type(), 1))
          .getResult();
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

  return buildArithmeticCondition(b, producer, condition);
}

/// Keep the flag producer in the expression when it is also part of the
/// instruction being lifted. A later consumer can compare operands directly.
FailureOr<Value> x86::buildArithmeticCondition(OpBuilder &b,
                                               Instruction *producer,
                                               Attribute condition) {
  Value lhs = producer->getOperand(0), rhs = producer->getOperand(1);
  Value result = producer->getResult(0);
  Type type = result.getType();
  bool subtract = isa<Sub, SubBorrow>(producer);
  bool withCarry = isa<AddCarry, SubBorrow>(producer);
  return buildCondition(b, condition, [&](Attribute flag) -> Value {
    if (isa<ZFAttr>(flag))
      return b.eq(result, b.constant(type, 0));
    if (isa<SFAttr>(flag))
      return b.slt(result, b.constant(type, 0));
    if (isa<PFAttr>(flag))
      return getParity(b, result);
    if (isa<And, Or, Xor>(producer))
      return b.constant(b.getI1Type(), 0);
    if (isa<AFAttr>(flag)) {
      // The carry or borrow into bit four is the difference between
      // its actual value and the sum of just the two input bits.
      Value carry = b.bitXor(b.bitXor(lhs, rhs), result);
      return extractFlag(b, carry, flag);
    }
    // ADOX uses OF for an independent unsigned carry chain.
    if (isa<CFAttr>(flag) ||
        (withCarry &&
         llvm::is_contained(cast<FlagsInterface>(producer).getReadFlags(),
                            flag))) {
      // An unsigned difference exceeds its minuend exactly on borrow.
      if (subtract && !withCarry)
        return b.ult(lhs, result);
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

void bir::registerX86Dialect(DialectRegistry &registry) {
  registry.addFlagAssembly<x86::FlagsAttr>("x86");
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"
      >();
  registry.addAttributes<
#define GET_ATTRDEF_LIST
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"
      >();
}
