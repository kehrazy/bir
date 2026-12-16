//===- BuiltinOps.cpp - Built-in expressions ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"

using namespace bir;

static ParseResult parseLocalityHint(OpAsmParser &parser, IntegerAttr &hint) {
  return parser.parseAttribute(hint, parser.getBuilder().getI32Type());
}

static void printLocalityHint(OpAsmPrinter &printer, Instruction *,
                              IntegerAttr hint) {
  printer.printAttributeWithoutType(hint);
}

#define GET_OP_CLASSES
#include "bir/IR/BuiltinOps.cpp.inc"

static BaseAndOffset getDisplacement(Value base, Value value, bool subtract) {
  auto constant = value.getOwner<Constant>();
  if (!constant || !isa<IntegerType>(base.getType()))
    return {};
  auto attr = dyn_cast<IntegerAttr>(constant.getValue());
  if (!attr || !attr.getValue().isSignedIntN(64))
    return {};
  int64_t offset = attr.getValue().getSExtValue();
  if (subtract && offset == INT64_MIN)
    return {};
  return {base, subtract ? -offset : offset};
}

BaseAndOffset Add::getBaseAndOffset() {
  if (getSsat() || getUsat())
    return {};
  auto result = getDisplacement(getLhs(), getRhs(), /*subtract=*/false);
  if (result.base)
    return result;
  return getDisplacement(getRhs(), getLhs(), /*subtract=*/false);
}

BaseAndOffset Sub::getBaseAndOffset() {
  if (getSsat() || getUsat())
    return {};
  return getDisplacement(getLhs(), getRhs(), /*subtract=*/true);
}

OperandRange AShr::getSignedOperands() { return getOperands().take_front(); }
OperandRange AShr::getUnsignedOperands() { return getOperands().drop_front(); }

ParseResult Unknown::parse(OpAsmParser &parser, InstructionState &result) {
  if (parser.parseQuestion())
    return failure();
  Type type = parser.getExpectedType();
  if (succeeded(parser.parseOptionalColon()) && parser.parseType(type))
    return failure();
  if (!type)
    return parser.emitError("expected a type for '?'");
  result.addTypes(type);
  return success();
}

void Unknown::print(OpAsmPrinter &printer) {
  printer << '?';
  if (getType() != printer.getExpectedType())
    printer << " : " << getType();
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

ParseResult Constant::parse(OpAsmParser &parser, InstructionState &result) {
  Attribute value;
  if (parser.parseAttribute(value))
    return failure();
  Type type = getLiteralType(value);
  if (!type)
    return parser.emitError("expected an integer or floating-point value");
  result.getOrAddProperties<Properties>().setValue(value);
  result.addTypes(type);
  return success();
}

void Constant::print(OpAsmPrinter &printer) {
  printer.printAttributeWithoutType(getValue());
  if (getType() != printer.getExpectedType())
    printer << " : " << getType();
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

ParseResult Deref::parse(OpAsmParser &parser, InstructionState &result) {
  Type element;
  if (parser.parseLSquare() ||
      parser.parseOperand(result.operands.emplace_back()) ||
      (succeeded(parser.parseOptionalComma()) &&
       parser.parseOperand(result.operands.emplace_back())) ||
      parser.parseRSquare() || parser.parseColon() || parser.parseType(element))
    return failure();
  result.addTypes(RefType::get(element));
  return parser.parseOptionalAttrDict(result.attributes);
}

void Deref::print(OpAsmPrinter &printer) {
  printer << '[' << getAddress();
  if (getStride())
    printer << ", " << getStride();
  printer << "] : " << getType().getElementType();
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

LogicalResult Deref::verify() {
  Type element = getType().getElementType();
  auto indices = dyn_cast<VectorType>(getAddress().getType());
  if (!indices && !getStride())
    return success();
  auto vector = dyn_cast<VectorType>(element);
  if (!vector ||
      (indices && indices.getShape() != vector.getShape().take_front()) ||
      (getStride() && getStride().getType() != getAddress().getType()))
    return emitOpError("incompatible vector addressing mode");
  return success();
}

static void printDereference(OpAsmPrinter &p, Deref ref) {
  p << '*';
  if (auto base = ref.getAddress().getOwner<Load>())
    p << base.getSource();
  else
    p << '(' << ref.getAddress() << ')';
  if (auto stride = ref.getStride()) {
    auto load = stride.getOwner<Load>();
    p << " {stride = " << (load ? Value(load.getSource()) : Value(stride))
      << '}';
  }
  p.printOptionalAttrDict(ref->getAttrs());
}

static bool isInputView(Value value) {
  return !value.getOwner() && value.getStorage() != value;
}

bool Load::printPretty(OpAsmPrinter &p) {
  if (!isInputView(getSource()))
    return false;
  p << getSource();
  return true;
}

ParseResult Load::parse(OpAsmParser &parser, InstructionState &result) {
  Value source;
  if (parser.parseLParen() || parser.parseOperand(source) ||
      parser.parseRParen())
    return failure();
  result.addOperands(source);
  result.addTypes(getElementTypeOrSelf(source.getType()));
  return success();
}

void Load::print(OpAsmPrinter &printer) {
  printer << '(' << getSource() << ')';
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

ParseResult Store::parse(OpAsmParser &parser, InstructionState &result) {
  if (result.operands.empty() &&
      parser.parseOperand(result.operands.emplace_back()))
    return failure();
  Type type = getElementTypeOrSelf(result.operands.front().getType());
  if (parser.parseEqual() ||
      parser.parseOperand(result.operands.emplace_back(), type))
    return failure();
  return parser.parseOptionalAttrDict(result.attributes);
}

void Store::print(OpAsmPrinter &printer) {
  printer << getDestination() << " = ";
  printer.printOperand(getSource(),
                       getElementTypeOrSelf(getDestination().getType()));
  printer.printOptionalAttrDict(getInstruction()->getAttrs());
}

LogicalResult Store::verify() {
  if (auto mask = getMaskAttr()) {
    auto vector = dyn_cast<VectorType>(getSource().getType());
    if (!vector || mask.empty() ||
        mask.getType() != VectorType::get(vector.getShape().take_front(),
                                          IntegerType::get(getContext(), 1)))
      return emitOpError("expected one mask bit per lane");
  }
  return success();
}

bool Store::printPretty(OpAsmPrinter &p) {
  auto load = getSource().getOwner<Load>();
  if (!getMask() && !isInputView(getDestination()) &&
      !(load && isInputView(load.getSource())))
    return false;
  if (auto memory = getDestination().getOwner<Deref>())
    printDereference(p, memory);
  else
    p << getDestination();
  p << " = ";
  if (auto memory = load ? load.getSource().getOwner<Deref>() : Deref())
    printDereference(p, memory);
  else
    p.printOperand(getSource(), getSource().getType());
  if (auto mask = getMask())
    p << " {mask = " << *mask << '}';
  p.printOptionalAttrDict(getInstruction()->getAttrs(), {"mask"});
  return true;
}

LogicalResult Barrier::verify() {
  if (!getLoads() && !getStores() && !getExecution() && !getFetch() &&
      !getPersistence())
    return emitOpError("expected an ordering scope");
  return success();
}

LogicalResult Cache::verify() {
  if (getAddress()) {
    auto byte = dyn_cast<IntegerType>(getAddress().getType().getElementType());
    if (!byte || byte.getWidth() != 8)
      return emitOpError("expected a byte reference to identify the line");
  }
  if (getDemote()) {
    if (!getAddress() || getInvalidate() || getWriteback() || getRelaxed())
      return emitOpError("demotion requires a single line and no other action");
  } else if (!getInvalidate() && !getWriteback())
    return emitOpError("expected writeback, invalidation or demotion");
  if (getRelaxed() && !getAddress())
    return emitOpError("relaxed ordering requires a single line");
  return success();
}

void Cache::getEffects(
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) {
  auto add = [&](MemoryEffects::Effect *effect) {
    if (getAddress())
      effects.emplace_back(effect, &getInstruction()->getOpOperand(0));
    else
      effects.emplace_back(effect);
  };
  add(MemoryEffects::Read::get());
  if (!getDemote())
    add(MemoryEffects::Write::get());
}

LogicalResult Prefetch::verify() {
  const APInt &hint = getLocalityHint().getValue();
  if (hint.getBitWidth() != 32 || hint.ugt(3))
    return emitOpError("expected an i32 locality hint between 0 and 3");
  if (static_cast<bool>(getIndices()) != static_cast<bool>(getMask()))
    return emitOpError("expected indices and mask together");
  if (getIndices() &&
      (!isBitsLike(getIndices().getType()) ||
       getMaskType(getIndices().getType()) != getMask().getType()))
    return emitOpError("expected one integer byte offset per mask bit");
  return success();
}

LogicalResult ParallelStore::verify() {
  auto destinations = getDestinations();
  auto sources = getSources();
  if (destinations.empty())
    return emitOpError("expected at least one destination");
  if (destinations.size() != sources.size())
    return emitOpError("expected one source per destination");
  for (auto [i, dest, source] : llvm::enumerate(destinations, sources))
    if (getElementTypeOrSelf(dest.getType()) != source.getType())
      return emitOpError("source #")
             << i << " must have the destination element type";
  return success();
}

static std::optional<uint64_t> getConstantTarget(Value target) {
  if (auto constant = target.getOwner<Constant>()) {
    const APInt &address = cast<IntegerAttr>(constant.getValue()).getValue();
    if (address.getActiveBits() <= 64)
      return address.getZExtValue();
  }
  return std::nullopt;
}

ControlFlow Trap::getControlFlow() { return ControlFlow::getTrap(); }

ControlFlow Call::getControlFlow() {
  return ControlFlow::getCall(getConstantTarget(getTarget()));
}

ControlFlow Jump::getControlFlow() {
  return ControlFlow::getJump(getConstantTarget(getTarget()));
}

ControlFlow Return::getControlFlow() { return ControlFlow::getReturn(); }

Unknown OpBuilder::unknown(Type type) { return Unknown::create(*this, type); }

Constant OpBuilder::constant(IntegerAttr value) {
  return Constant::create(*this, value);
}

Constant OpBuilder::constant(FloatAttr value) {
  return Constant::create(*this, value);
}

Constant OpBuilder::constant(Type type, int64_t value) {
  return Constant::create(*this, type, value);
}

Load OpBuilder::load(Value source) { return Load::create(*this, source); }

Deref OpBuilder::deref(Type elementType, Value address) {
  return Deref::create(*this, RefType::get(elementType), address);
}

Store OpBuilder::store(Value destination, Value source) {
  return Store::create(*this, destination, source);
}

ParallelStore OpBuilder::parallelStore(ValueRange destinations,
                                       ValueRange sources) {
  return ParallelStore::create(*this, destinations, sources);
}

Exchange OpBuilder::exchange(Value lhs, Value rhs) {
  return Exchange::create(*this, lhs, rhs);
}

Add OpBuilder::add(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Add::create(*this, lhs, rhs, flags);
}

Sub OpBuilder::sub(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Sub::create(*this, lhs, rhs, flags);
}

template <typename Op>
static Op saturate(Op op, Saturation mode) {
  UnitAttr unit = UnitAttr::get(op.getContext());
  if (mode == Saturation::Signed)
    op.setSsatAttr(unit);
  else
    op.setUsatAttr(unit);
  return op;
}

Add OpBuilder::add(Value lhs, Value rhs, Saturation saturation) {
  return saturate(add(lhs, rhs), saturation);
}

Sub OpBuilder::sub(Value lhs, Value rhs, Saturation saturation) {
  return saturate(sub(lhs, rhs), saturation);
}

Mul OpBuilder::mul(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Mul::create(*this, lhs, rhs, flags);
}

MulSIExtended OpBuilder::mulsiExtended(Value lhs, Value rhs,
                                       FlagWriteAttrInterface flags) {
  return MulSIExtended::create(*this, lhs, rhs, flags);
}

MulUIExtended OpBuilder::muluiExtended(Value lhs, Value rhs,
                                       FlagWriteAttrInterface flags) {
  return MulUIExtended::create(*this, lhs, rhs, flags);
}

DivSI OpBuilder::divsi(Value lhs, Value rhs) {
  return DivSI::create(*this, lhs, rhs);
}

DivUI OpBuilder::divui(Value lhs, Value rhs) {
  return DivUI::create(*this, lhs, rhs);
}

RemSI OpBuilder::remsi(Value lhs, Value rhs) {
  return RemSI::create(*this, lhs, rhs);
}

RemUI OpBuilder::remui(Value lhs, Value rhs) {
  return RemUI::create(*this, lhs, rhs);
}

LogicalResult IsFPClass::verify() {
  auto bit = getBit();
  if (cast<IntegerType>(bit.getType()).getWidth() != 32 ||
      bit.getValue().ugt(llvm::fcAllFlags))
    return emitOpError("expected an i32 mask of floating-point classes");
  return success();
}

IsFPClass OpBuilder::isFPClass(Value input, llvm::FPClassTest classes) {
  return IsFPClass::create(*this, input, classes);
}

IPowI OpBuilder::ipowi(Value base, Value exponent) {
  return IPowI::create(*this, base, exponent);
}

MaximumF OpBuilder::maximumf(Value lhs, Value rhs) {
  return MaximumF::create(*this, lhs, rhs);
}

MinimumF OpBuilder::minimumf(Value lhs, Value rhs) {
  return MinimumF::create(*this, lhs, rhs);
}

MaximumNumF OpBuilder::maximumnumf(Value lhs, Value rhs) {
  return MaximumNumF::create(*this, lhs, rhs);
}

MinimumNumF OpBuilder::minimumnumf(Value lhs, Value rhs) {
  return MinimumNumF::create(*this, lhs, rhs);
}

MaxSI OpBuilder::maxsi(Value lhs, Value rhs) {
  return MaxSI::create(*this, lhs, rhs);
}

MaxUI OpBuilder::maxui(Value lhs, Value rhs) {
  return MaxUI::create(*this, lhs, rhs);
}

MinSI OpBuilder::minsi(Value lhs, Value rhs) {
  return MinSI::create(*this, lhs, rhs);
}

MinUI OpBuilder::minui(Value lhs, Value rhs) {
  return MinUI::create(*this, lhs, rhs);
}

Eq OpBuilder::eq(Value lhs, Value rhs) { return Eq::create(*this, lhs, rhs); }

SLt OpBuilder::slt(Value lhs, Value rhs) {
  return SLt::create(*this, lhs, rhs);
}

ULt OpBuilder::ult(Value lhs, Value rhs) {
  return ULt::create(*this, lhs, rhs);
}

ZExt OpBuilder::zext(Type type, Value input) {
  return ZExt::create(*this, type, input);
}

SExt OpBuilder::sext(Type type, Value input) {
  return SExt::create(*this, type, input);
}

Trunc OpBuilder::trunc(Type type, Value input) {
  return Trunc::create(*this, type, input);
}

Bitcast OpBuilder::bitcast(Type type, Value input) {
  return Bitcast::create(*this, type, input);
}

Select OpBuilder::select(Value condition, Value trueValue, Value falseValue) {
  return Select::create(*this, condition, trueValue, falseValue);
}

And OpBuilder::bitAnd(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return And::create(*this, lhs, rhs, flags);
}

Or OpBuilder::bitOr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Or::create(*this, lhs, rhs, flags);
}

Xor OpBuilder::bitXor(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Xor::create(*this, lhs, rhs, flags);
}

FShl OpBuilder::fshl(Value high, Value low, Value count,
                     FlagWriteAttrInterface flags) {
  return FShl::create(*this, high, low, count, flags);
}

FShr OpBuilder::fshr(Value high, Value low, Value count,
                     FlagWriteAttrInterface flags) {
  return FShr::create(*this, high, low, count, flags);
}

Shl OpBuilder::shl(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Shl::create(*this, lhs, rhs, flags);
}

LShr OpBuilder::lshr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return LShr::create(*this, lhs, rhs, flags);
}

AShr OpBuilder::ashr(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return AShr::create(*this, lhs, rhs, flags);
}

Add OpBuilder::add(Value lhs, Value rhs, Value roundingMode) {
  return Add::create(*this, lhs, rhs, {}, roundingMode);
}

Sub OpBuilder::sub(Value lhs, Value rhs, Value roundingMode) {
  return Sub::create(*this, lhs, rhs, {}, roundingMode);
}

Mul OpBuilder::mul(Value lhs, Value rhs, Value roundingMode) {
  return Mul::create(*this, lhs, rhs, {}, roundingMode);
}

Div OpBuilder::div(Value lhs, Value rhs, Value roundingMode) {
  return Div::create(*this, lhs, rhs, {}, roundingMode);
}

Frexp OpBuilder::frexp(Value input) { return Frexp::create(*this, input); }

Ldexp OpBuilder::ldexp(Value input, Value exponent, Value roundingMode) {
  return Ldexp::create(*this, input, exponent, roundingMode);
}

Exp2 OpBuilder::exp2(Value input, Value roundingMode) {
  return Exp2::create(*this, input, roundingMode);
}

Exp2M1 OpBuilder::exp2m1(Value input, Value roundingMode) {
  return Exp2M1::create(*this, input, roundingMode);
}

Log2 OpBuilder::log2(Value input, Value roundingMode) {
  return Log2::create(*this, input, roundingMode);
}

Log2P1 OpBuilder::log2p1(Value input, Value roundingMode) {
  return Log2P1::create(*this, input, roundingMode);
}

Atan2 OpBuilder::atan2(Value y, Value x, Value roundingMode) {
  return Atan2::create(*this, y, x, roundingMode);
}

Cos OpBuilder::cos(Value input, Value roundingMode) {
  return Cos::create(*this, input, roundingMode);
}

Sin OpBuilder::sin(Value input, Value roundingMode) {
  return Sin::create(*this, input, roundingMode);
}

Tan OpBuilder::tan(Value input, Value roundingMode) {
  return Tan::create(*this, input, roundingMode);
}

Rsqrt OpBuilder::rsqrt(Value input, Value roundingMode) {
  return Rsqrt::create(*this, input, roundingMode);
}

Sqrt OpBuilder::sqrt(Value input, Value roundingMode) {
  return Sqrt::create(*this, input, roundingMode);
}

Rint OpBuilder::rint(Value input, Value roundingMode) {
  return Rint::create(*this, input, roundingMode);
}

NearbyInt OpBuilder::nearbyint(Value input, Value roundingMode) {
  return NearbyInt::create(*this, input, roundingMode);
}

FMA OpBuilder::fma(Value lhs, Value rhs, Value addend, Value roundingMode) {
  return FMA::create(*this, lhs, rhs, addend, roundingMode);
}

Call OpBuilder::call(Value target) { return Call::create(*this, target); }

Nop OpBuilder::nop() { return Nop::create(*this); }

Trap OpBuilder::trap(Value code) { return Trap::create(*this, code); }

ExtF OpBuilder::extf(Type type, Value input) {
  return ExtF::create(*this, type, input);
}

TruncF OpBuilder::truncf(Type type, Value input, Value roundingMode) {
  return TruncF::create(*this, type, input, roundingMode);
}

SIToFP OpBuilder::sitofp(Type type, Value input, Value roundingMode) {
  return SIToFP::create(*this, type, input, roundingMode);
}

UIToFP OpBuilder::uitofp(Type type, Value input, Value roundingMode) {
  return UIToFP::create(*this, type, input, roundingMode);
}

FPToSI OpBuilder::fptosi(Type type, Value input, Value roundingMode) {
  return FPToSI::create(*this, type, input, roundingMode);
}

FPToUI OpBuilder::fptoui(Type type, Value input, Value roundingMode) {
  return FPToUI::create(*this, type, input, roundingMode);
}

FPToSISat OpBuilder::fptosiSat(Type type, Value input, Value roundingMode) {
  return FPToSISat::create(*this, type, input, roundingMode);
}

FPToUISat OpBuilder::fptouiSat(Type type, Value input, Value roundingMode) {
  return FPToUISat::create(*this, type, input, roundingMode);
}

CountLeadingZeros OpBuilder::ctlz(Value input, FlagWriteAttrInterface flags) {
  return CountLeadingZeros::create(*this, input, flags);
}

Neg OpBuilder::neg(Value input) { return Neg::create(*this, input); }

BitReverse OpBuilder::bitReverse(Value input) {
  return BitReverse::create(*this, input);
}

CountTrailingZeros OpBuilder::cttz(Value input, FlagWriteAttrInterface flags) {
  return CountTrailingZeros::create(*this, input, flags);
}

CtPop OpBuilder::ctpop(Value input, FlagWriteAttrInterface flags) {
  return CtPop::create(*this, input, flags);
}

Lt OpBuilder::lt(Value lhs, Value rhs, FlagWriteAttrInterface flags) {
  return Lt::create(*this, lhs, rhs, flags);
}

AddCarry OpBuilder::addCarry(Value lhs, Value rhs, Value carry,
                             FlagWriteAttrInterface flags) {
  return AddCarry::create(*this, lhs, rhs, carry, flags);
}

SubBorrow OpBuilder::subBorrow(Value lhs, Value rhs, Value carry,
                               FlagWriteAttrInterface flags) {
  return SubBorrow::create(*this, lhs, rhs, carry, flags);
}

Jump OpBuilder::jump(uint64_t address) {
  return jump(constant(getIntegerAttr(getI64Type(), APInt(64, address))));
}

Jump OpBuilder::jump(Value target) { return Jump::create(*this, target); }

Return OpBuilder::ret(Value value) { return Return::create(*this, value); }

Value bir::operator+(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).add(lhs, rhs);
}

Value bir::operator-(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).sub(lhs, rhs);
}

Value bir::operator*(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).mul(lhs, rhs);
}

Value bir::operator/(Value lhs, Value rhs) {
  return OpBuilder(lhs.getContext()).div(lhs, rhs);
}
