//===- BuiltinOps.td - Built-in expressions ----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINOPS_TD
#define BIR_IR_BUILTINOPS_TD

include "bir/IR/BuiltinTypes.td"
include "bir/IR/OpBase.td"
include "bir/IR/OpAsmInterface.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/DataFlowInterfaces.td"
include "bir/Interfaces/FlagInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

// Expression syntax replaces the mnemonic as well as the operation body.
class BIR_Expression<string mnemonic, list<Trait> traits = [],
                     code declarations = [{}]> : BIR_Op<mnemonic, traits> {
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    static void printOpName(::bir::Instruction *, ::bir::OpAsmPrinter &,
                            ::llvm::StringRef) {}
  }] # declarations;
}

def BIR_Unknown : BIR_Expression<"unknown", [NoMemoryEffect]> {
  let summary = "A value whose origin is unknown";
  let results = (outs AnyValue:$value);
}

def BIR_Constant : BIR_Expression<"constant", [ConstantLike, NoMemoryEffect,
    PredOpTrait<"value must have the result element type",
      CPred<"::bir::getLiteralType($value) == ::bir::getLiteralType($result.getType())">>]> {
  let summary = "A scalar constant, uniform across vector elements";
  let arguments = (ins ConfinedProp<BIR_AttrProp,
      CPred<"static_cast<bool>(::bir::getLiteralType($_self))">,
      "integer or floating-point value">:$value);
  let results = (outs BIR_Numeric:$result);
  let builders = [
    OpBuilder<(ins "::bir::IntegerAttr":$value), [{
      build($_builder, $_state, value.getType(), value);
    }]>,
    OpBuilder<(ins "::bir::FloatAttr":$value), [{
      build($_builder, $_state, value.getType(), value);
    }]>,
    OpBuilder<(ins "::bir::Type":$type, "int64_t":$value), [{
      auto element = ::bir::getLiteralType(type);
      if (auto fp = ::llvm::dyn_cast<::bir::FloatType>(element))
        build($_builder, $_state, type, $_builder.getFloatAttr(fp, value));
      else
        build($_builder, $_state, type, $_builder.getIntegerAttr(element, value));
    }]>
  ];
}

def BIR_Deref : BIR_Expression<"deref", [MemoryReferenceOpInterface, NoMemoryEffect]> {
  let summary = "Refer to storage at an address";
  let description = [{
    A dereference identifies a typed location without accessing its contents.
    A read-modify-write expression can share the same reference between its
    load and its store. Vector accesses use consecutive elements, a byte
    stride or one address per lane.
  }];
  let arguments = (ins BitsLike:$address, Optional<AnyBits>:$stride);
  let results = (outs BIR_Ref:$result);
  let hasVerifier = 1;
}

def BIR_Load : BIR_Op<"load", [LoadOpInterface,
    DeclareOpInterfaceMethods<OpAsmOpInterface, ["printPretty"]>,
    PredOpTrait<"result must have the source element type",
      CPred<"::bir::getElementTypeOrSelf($source.getType()) == $result.getType()">>]> {
  let hasCustomAssemblyFormat = 1;
  let summary = "Read the current value of the source";
  let arguments = (ins Arg<AnyValue, "source", [MemRead]>:$source);
  let results = (outs AnyValue:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$source), [{
      build($_builder, $_state, ::bir::getElementTypeOrSelf(source.getType()),
            source);
    }]>
  ];
}

def BIR_Store : BIR_Expression<"store", [StoreOpInterface,
    DeclareOpInterfaceMethods<OpAsmOpInterface, ["printPretty"]>,
    PredOpTrait<"source must have the destination element type",
      CPred<"::bir::getElementTypeOrSelf($destination.getType()) == "
            "$source.getType()">>]> {
  let summary = "Write the source expression to the destination";
  let description = [{
    A typed mask names a predicate in the surrounding scope. Each bit
    enables one outer element, including all its fields for a segmented
    access. A disabled memory lane performs no access.
  }];
  let arguments = (ins Arg<AnyValue, "destination", [MemWrite]>:$destination,
                       AnyValue:$source, OptionalAttr<BIR_StringAttr>:$mask);
  let hasVerifier = 1;
}

def BIR_Cache : BIR_Op<"cache", [
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>]> {
  let summary = "Write back, invalidate or demote cached data";
  let description = [{
    A byte reference identifies the containing line. An absent reference
    selects the entire cache. Writeback precedes invalidation when both are
    requested. A relaxed request can overlap requests for other lines.
    Demotion is a hint to move a line further from the processor.
  }];
  let arguments = (ins Optional<BIR_Ref>:$address, BIR_UnitAttr:$writeback,
                       BIR_UnitAttr:$invalidate, BIR_UnitAttr:$relaxed,
                       BIR_UnitAttr:$demote);
  let assemblyFormat = "`(` ($address^)? `)` attr-dict";
  let hasVerifier = 1;
}

def BIR_Prefetch : BIR_Op<"prefetch", [AttrSizedOperandSegments]> {
  let summary = "Hint that the selected addresses will be used soon";
  let description = [{
    As in memref.prefetch, locality ranges from 0 (no temporal reuse)
    to 3 (high temporal reuse). The access kind describes the future use.
    A write hint does not modify the contents of the referenced storage.
    With indices and a mask, issue one hint per active lane using signed
    byte offsets from the base, as in vector.gather and vector.scatter.
  }];
  let arguments = (ins Arg<BIR_Ref, "prefetch address", [MemRead]>:$base,
                       Optional<BIR_Vector>:$indices, Optional<BIR_Vector>:$mask,
                       BIR_UnitAttr:$isWrite, BIR_IntegerAttr:$localityHint,
                       BIR_UnitAttr:$isDataCache);
  let assemblyFormat = [{
    `(` $base (`,` $indices^ `,` $mask)? `)` `,`
    (`write` $isWrite^) : (`read`)? `,` `locality` `<`
    custom<LocalityHint>($localityHint) `>` `,`
    (`data` $isDataCache^) : (`instr`)? attr-dict
  }];
  let hasVerifier = 1;
}

def BIR_ParallelStore : BIR_Op<"parallel_store", [AttrSizedOperandSegments]> {
  let summary = "Assign several locations using the same incoming state";
  let description = [{
    Evaluate every destination address and source expression before the
    first write. Commit the writes in operand order, so the last assignment
    wins when two destinations coincide. This evaluation order alone does
    not make memory accesses atomic.
  }];
  let arguments = (ins
    Arg<Variadic<AnyValue>, "destinations", [MemWrite]>:$destinations,
    Variadic<AnyValue>:$sources);
  let assemblyFormat = [{
    `(` $destinations `)` `=` `(` $sources `)` attr-dict
  }];
  let hasVerifier = 1;
}

def BIR_Exchange : BIR_Op<"exchange", [
    PredOpTrait<"expected locations with the same element type",
      CPred<"::bir::getElementTypeOrSelf($lhs.getType()) == "
            "::bir::getElementTypeOrSelf($rhs.getType())">>]> {
  let summary = "Atomically exchange the contents of two locations";
  let description = [{
    Both locations are evaluated before either write. The exchange is
    indivisible with respect to other accesses to the same memory.
  }];
  let arguments = (ins Arg<AnyValue, "left location", [MemRead, MemWrite]>:$lhs,
                       Arg<AnyValue, "right location", [MemRead, MemWrite]>:$rhs);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` attr-dict";
}

class BIR_InfixOp<string mnemonic, string symbol, int precedence,
                  list<Trait> traits, code extra = [{}], code declarations = [{}]>
    : BIR_Expression<mnemonic, !listconcat([OpAsmOpInterface, NoMemoryEffect], traits), [{
    static ::llvm::StringRef getAsmOperator() { return "}] # symbol # [{"; }
    static unsigned getAsmPrecedence() { return }] # precedence # [{; }
  }] # declarations> {
  let extraClassDefinition = [{
    ::bir::ParseResult $_cppClass::parse(::bir::OpAsmParser &parser,
                                        ::bir::InstructionState &result) {
      if (parser.parseLParen() || parser.parseOperandList(result.operands) ||
          parser.parseRParen())
        return ::llvm::failure();
      if (result.operands.empty())
        return parser.emitError("expected operands");
      ::bir::Type type = getAsmResultType(result.operands.front().getType());
      if (::llvm::succeeded(parser.parseOptionalColon()) && parser.parseType(type))
        return ::llvm::failure();
      result.addTypes(type);
      return ::llvm::success();
    }
    void $_cppClass::print(::bir::OpAsmPrinter &printer) {
      if (getInstruction()->getNumOperands() != 2)
        printer.printFunctionalOp(getInstruction());
      else
        printer.printBinaryOp(getLhs(), getAsmOperator(), getRhs(),
                              getAsmPrecedence());
      printer.printOptionalAttrDict(getInstruction()->getAttrs());
    }
  }] # extra;
}

def SupportedFlagWrite : PredOpTrait<
    "unsupported flag write for this operation",
    CPred<"!$flags || $flags.supportsProducer($_raw_insn)">>;

class BIR_BinaryOp<string mnemonic, string symbol, int precedence,
                   list<Trait> traits = []>
    : BIR_InfixOp<mnemonic, symbol, precedence,
                  !listconcat([SameOperandsAndResultType, FlagsInterface,
                               SupportedFlagWrite], traits)> {
  let arguments = (ins BitsLike:$lhs, BitsLike:$rhs,
                       OptionalAttr<FlagWriteAttrInterface>:$flags);
  let results = (outs BitsLike:$result);
}

def OneRoundingMode : PredOpTrait<
    "dynamic rounding excludes an explicit rounding mode",
    CPred<"!$dynamicRounding || !$roundingMode">>;

class BIR_ArithmeticOp<string mnemonic, string symbol, int precedence,
                       list<Trait> traits = [], Type dataType = BIR_Numeric,
                       code extra = [{}]>
    : BIR_InfixOp<mnemonic, symbol, precedence,
                  !listconcat([FlagsInterface, SupportedFlagWrite, OneRoundingMode,
                    PredOpTrait<"rounding requires floating-point operands",
                      CPred<"(!$roundingMode && !$dynamicRounding) || "
                            "::bir::isFloatLike($lhs.getType())">>],
                    traits), [{
    ::bir::LogicalResult $_cppClass::verify() {
      return ::bir::OpTrait::impl::verifySameOperandsAndResultType(
          getInstruction(), 2);
    }
  }] # extra> {
  string arithmeticDescription = [{
    The element type determines the arithmetic. Integer results wrap at the
    element width. Floating-point results round to nearest with ties to even
    unless a rounding direction is supplied. The two-bit direction encodes
    nearest (0), toward negative infinity (1), toward positive infinity (2)
    or toward zero (3). With `dynamicRounding`, the current floating-point
    environment supplies the mode, including any additional directions
    supported by the architecture.
  }];
  let description = arithmeticDescription;
  dag commonArgs = (ins dataType:$lhs, dataType:$rhs,
                        OptionalAttr<FlagWriteAttrInterface>:$flags,
                        Optional<Bits<2>>:$roundingMode,
                        BIR_UnitAttr:$dynamicRounding);
  let arguments = commonArgs;
  let results = (outs dataType:$result);
  let hasVerifier = 1;
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs,
                   CArg<"::bir::FlagWriteAttrInterface", "{}">:$flags,
                   CArg<"::bir::Value", "{}">:$roundingMode), [{
      build($_builder, $_state, lhs.getType(), lhs, rhs, flags, roundingMode);
    }]>
  ];
}

class BIR_AddSubOp<string mnemonic, string symbol, list<Trait> traits = []>
    : BIR_ArithmeticOp<mnemonic, symbol, 5, !listconcat(traits, [
        DeclareOpInterfaceMethods<OffsetOpInterface>,
        DeclareOpInterfaceMethods<SignedOperandsOpInterface, ["getSignedOperands"]>,
        DeclareOpInterfaceMethods<UnsignedOperandsOpInterface, ["getUnsignedOperands"]>,
        PredOpTrait<"expected at most one saturation mode",
                    CPred<"!$ssat || !$usat">>,
        PredOpTrait<"saturation requires integer operands",
                    CPred<"(!$ssat && !$usat) || ::bir::isBitsLike($lhs.getType())">>
    ]), BIR_Numeric, [{
    ::bir::OperandRange $_cppClass::getSignedOperands() {
      return getOperands().take_front(getSsat() ? 2 : 0);
    }
    ::bir::OperandRange $_cppClass::getUnsignedOperands() {
      return getOperands().take_front(getUsat() ? 2 : 0);
    }
  }]> {
  let arguments = !con(commonArgs, (ins BIR_UnitAttr:$ssat, BIR_UnitAttr:$usat));
  let description = arithmeticDescription # [{
    With `ssat` or `usat`, interpret both operands as signed or unsigned
    integers respectively. Clamp the exact result to the corresponding
    element range before storing it. Saturation is independent per lane.
  }];
}

def BIR_Add : BIR_AddSubOp<"add", "+", [Commutative]> {
  let summary = "Add two values elementwise";
}

def BIR_Sub : BIR_AddSubOp<"sub", "-"> {
  let summary = "Subtract two values elementwise";
}

def BIR_Mul : BIR_ArithmeticOp<"mul", "*", 6, [Commutative]> {
  let summary = "Multiply two values elementwise";
}

class BIR_ExtendedMulOp<string mnemonic, Trait interpretation>
    : BIR_Op<mnemonic, [interpretation,
    NoMemoryEffect, Commutative, SameOperandsAndResultType, FlagsInterface,
    SupportedFlagWrite]> {
  let description = [{
    Multiply two N-bit integers to produce the full 2N-bit product. The
    results are its low and high halves, in that order. The low half is
    identical to ordinary wrapping multiplication. Vector elements are
    multiplied independently.
  }];
  let arguments = (ins BitsLike:$lhs, BitsLike:$rhs,
                       OptionalAttr<FlagWriteAttrInterface>:$flags);
  let results = (outs BitsLike:$low, BitsLike:$high);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` attr-dict";
}

def BIR_MulSIExtended : BIR_ExtendedMulOp<"mulsi_extended",
    SignedOperandsOpInterface> {
  let summary = "Return both halves of a signed product";
}

def BIR_MulUIExtended : BIR_ExtendedMulOp<"mului_extended",
    UnsignedOperandsOpInterface> {
  let summary = "Return both halves of an unsigned product";
}

def BIR_Div : BIR_ArithmeticOp<"div", "/", 6, [], BIR_FloatLike> {
  let summary = "Divide two floating-point values elementwise";
}

class BIR_IntegerDivisionOp<string mnemonic, Trait interpretation>
    : BIR_Op<mnemonic, [interpretation,
    NoMemoryEffect, SameOperandsAndResultType]> {
  let description = [{
    Divide elementwise, rounding the quotient toward zero. The remainder
    has the sign of the dividend or is zero. Division by zero and signed
    division of the minimum value by -1 are undefined. An architecture that
    traps on these inputs must guard the operation.
  }];
  let arguments = (ins BitsLike:$lhs, BitsLike:$rhs);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` attr-dict";
}

def BIR_DivSI : BIR_IntegerDivisionOp<"divsi",
    SignedOperandsOpInterface> {
  let summary = "Compute the signed integer quotient";
}

def BIR_DivUI : BIR_IntegerDivisionOp<"divui",
    UnsignedOperandsOpInterface> {
  let summary = "Compute the unsigned integer quotient";
}

def BIR_RemSI : BIR_IntegerDivisionOp<"remsi",
    SignedOperandsOpInterface> {
  let summary = "Compute the signed integer remainder";
}

def BIR_RemUI : BIR_IntegerDivisionOp<"remui",
    UnsignedOperandsOpInterface> {
  let summary = "Compute the unsigned integer remainder";
}

class BIR_CarryOp<string mnemonic> : BIR_Op<mnemonic, [
    NoMemoryEffect, FlagsInterface, SupportedFlagWrite,
    PredOpTrait<"expected matching data operands and result",
      CPred<"$lhs.getType() == $rhs.getType() && "
            "$lhs.getType() == $result.getType()">>,
    PredOpTrait<"expected one carry bit per element",
      CPred<"$carry.getType() == ::bir::getMaskType($lhs.getType())">>]> {
  let arguments = (ins BitsLike:$lhs, BitsLike:$rhs, BitsLike:$carry,
                       OptionalAttr<FlagWriteAttrInterface>:$flags);
  let results = (outs BitsLike:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs, "::bir::Value":$carry,
                   CArg<"::bir::FlagWriteAttrInterface", "{}">:$flags), [{
      build($_builder, $_state, lhs.getType(), lhs, rhs, carry, flags);
    }]>
  ];
  let assemblyFormat = "`(` $lhs `,` $rhs `,` $carry `)` `:` type($result) attr-dict";
}

def BIR_AddCarry : BIR_CarryOp<"addcarry"> {
  let summary = "Add two integers and a carry bit, wrapping at the element width";
}

def BIR_SubBorrow : BIR_CarryOp<"subborrow"> {
  let summary = "Subtract the right operand and the borrow bit from the left operand";
}

class BIR_CountOp<string mnemonic> : BIR_Op<mnemonic, [
    SameOperandsAndResultType, NoMemoryEffect, FlagsInterface,
    SupportedFlagWrite]> {
  let arguments = (ins BitsLike:$input, OptionalAttr<FlagWriteAttrInterface>:$flags);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $input `)` attr-dict";
}

def BIR_Neg : BIR_Op<"neg", [NoMemoryEffect, SameOperandsAndResultType]> {
  let summary = "Negate each numeric element";
  let description = [{
    Integer negation wraps at the element width. Floating-point negation
    inverts only the sign bit, as in LLVM fneg. This preserves NaN payloads,
    exchanges the two zeros and performs no rounding.
  }];
  let arguments = (ins BIR_Numeric:$input);
  let results = (outs BIR_Numeric:$result);
  let assemblyFormat = "`(` $input `)` attr-dict";
}

def BIR_BitReverse : BIR_Op<"bitreverse", [
    NoMemoryEffect, SameOperandsAndResultType]> {
  let summary = "Reverse the order of the bits in each integer";
  let description = [{
    Bit i of an N-bit element becomes bit N-1-i of that element. As with
    llvm.bitreverse, the order of the vector elements is unchanged.
  }];
  let arguments = (ins BitsLike:$input);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $input `)` attr-dict";
}

def BIR_CountLeadingZeros : BIR_CountOp<"ctlz"> {
  let summary = "Count leading zero bits in each integer";
  let description = [{ A zero input yields the element width. }];
}

def BIR_CountTrailingZeros : BIR_CountOp<"cttz"> {
  let summary = "Count trailing zero bits in each integer";
  let description = [{ A zero input yields the element width. }];
}

def BIR_CtPop : BIR_CountOp<"ctpop"> {
  let summary = "Count set bits in each integer";
}

def BIR_IPowI : BIR_Op<"ipowi", [NoMemoryEffect, SameOperandsAndResultType]> {
  let summary = "Raise signed integers to integer powers elementwise";
  let description = [{
    As in math.ipowi, the base, exponent and result share an integer type.
    A zero exponent gives one. Positive powers wrap at the element width.
    Negative powers truncate toward zero, with a zero base undefined.
  }];
  let arguments = (ins BitsLike:$base, BitsLike:$exponent);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $base `,` $exponent `)` attr-dict";
}

class BIR_FloatMinMax<string mnemonic> : BIR_Op<mnemonic, [
    NoMemoryEffect, SameOperandsAndResultType, Commutative]> {
  let description = [{
    As in arith.minimumf and arith.maximumf, negative zero compares less
    than positive zero. A NaN in either operand produces a NaN.
  }];
  let arguments = (ins BIR_FloatLike:$lhs, BIR_FloatLike:$rhs);
  let results = (outs BIR_FloatLike:$result);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` attr-dict";
}

def BIR_MaximumF : BIR_FloatMinMax<"maximumf"> {
  let summary = "Compute the floating-point maximum elementwise";
}

def BIR_MinimumF : BIR_FloatMinMax<"minimumf"> {
  let summary = "Compute the floating-point minimum elementwise";
}

class BIR_FloatMinMaxNum<string mnemonic> : BIR_FloatMinMax<mnemonic> {
  let description = [{
    Follow IEEE 754-2019 minimumNumber and maximumNumber, as in
    arith.minimumnumf and arith.maximumnumf. A single NaN selects the
    numeric operand. Two NaNs produce a NaN. Negative zero compares
    less than positive zero.
  }];
}

def BIR_MinimumNumF : BIR_FloatMinMaxNum<"minimumnumf"> {
  let summary = "Compute the floating-point minimumNumber elementwise";
}

def BIR_MaximumNumF : BIR_FloatMinMaxNum<"maximumnumf"> {
  let summary = "Compute the floating-point maximumNumber elementwise";
}

class BIR_IntegerMinMax<string mnemonic> : BIR_Op<mnemonic, [
    NoMemoryEffect, SameOperandsAndResultType, Commutative]> {
  let arguments = (ins BitsLike:$lhs, BitsLike:$rhs);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` attr-dict";
}

def BIR_MaxSI : BIR_IntegerMinMax<"maxsi"> {
  let summary = "Select the greater signed integer in each lane";
}

def BIR_MaxUI : BIR_IntegerMinMax<"maxui"> {
  let summary = "Select the greater unsigned integer in each lane";
}

def BIR_MinSI : BIR_IntegerMinMax<"minsi"> {
  let summary = "Select the smaller signed integer in each lane";
}

def BIR_MinUI : BIR_IntegerMinMax<"minui"> {
  let summary = "Select the smaller unsigned integer in each lane";
}

class BIR_FunnelShift<string mnemonic> : BIR_Op<mnemonic, [
    NoMemoryEffect, SameOperandsAndResultType, FlagsInterface,
    SupportedFlagWrite]> {
  let description = [{
    Concatenate high and low in that order. Shift by the unsigned count
    modulo the element width, independently for each vector lane. A left
    shift returns the high half, a right shift returns the low half.
    Passing the same value twice rotates it, as in llvm.fshl and llvm.fshr.
  }];
  let arguments = (ins BitsLike:$high, BitsLike:$low, BitsLike:$count,
                       OptionalAttr<FlagWriteAttrInterface>:$flags);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $high `,` $low `,` $count `)` attr-dict";
}

def BIR_FShl : BIR_FunnelShift<"fshl"> {
  let summary = "Funnel shift left";
}

def BIR_FShr : BIR_FunnelShift<"fshr"> {
  let summary = "Funnel shift right";
}

def BIR_Shl : BIR_BinaryOp<"shl", "<<", 4> {
  let summary = "Shift left, filling vacated bits with zeros";
  let description = [{
    The unsigned shift amount applies independently to each element. A shift
    by at least the element width gives zero.
  }];
}

def BIR_LShr : BIR_BinaryOp<"lshr", "u>>", 4, [UnsignedOperandsOpInterface]> {
  let summary = "Shift right, filling vacated bits with zeros";
  let description = [{
    The unsigned shift amount applies independently to each element. A shift
    by at least the element width gives zero.
  }];
}

def BIR_AShr : BIR_BinaryOp<"ashr", "s>>", 4, [
    DeclareOpInterfaceMethods<SignedOperandsOpInterface, ["getSignedOperands"]>,
    DeclareOpInterfaceMethods<UnsignedOperandsOpInterface, ["getUnsignedOperands"]>]> {
  let summary = "Shift right, filling vacated bits with the sign bit";
  let description = [{
    The unsigned shift amount applies independently to each element. A shift
    by at least the element width replicates the sign bit throughout.
  }];
}

def BIR_And : BIR_BinaryOp<"and", "&", 2, [Commutative]> {
  let summary = "Bitwise conjunction";
}

def BIR_Xor : BIR_BinaryOp<"xor", "^", 1, [Commutative]> {
  let summary = "Bitwise exclusive disjunction";
}

def BIR_Or : BIR_BinaryOp<"or", "|", 0, [Commutative]> {
  let summary = "Bitwise disjunction";
}

class BIR_UnaryFloatOp<string mnemonic> : BIR_Op<mnemonic, [NoMemoryEffect,
    OneRoundingMode,
    PredOpTrait<"expected matching input and result types",
      CPred<"$input.getType() == $result.getType()">>]> {
  let results = (outs BIR_FloatLike:$result);
  let arguments = (ins BIR_FloatLike:$input, Optional<Bits<2>>:$roundingMode,
                       BIR_UnitAttr:$dynamicRounding);
  let builders = [
    OpBuilder<(ins "::bir::Value":$input, CArg<"::bir::Value", "{}">:$roundingMode), [{
      build($_builder, $_state, input.getType(), input, roundingMode);
    }]>
  ];
  let assemblyFormat = [{
    `(` $input (`,` $roundingMode^)? `)` `:` type($result) attr-dict
  }];
}

def BIR_Frexp : BIR_Op<"frexp", [NoMemoryEffect,
    TypesMatchWith<"fraction type must match the input",
                   "input", "fraction", "$_self">,
    TypesMatchWith<"exponent must have integer elements of the same width",
                   "input", "exponent", "::bir::getIntSameWidth($_self)">]> {
  let summary = "Split each floating-point element into a fraction and exponent";
  let description = [{
    As in llvm.frexp, a finite nonzero input is fraction times two raised
    to the signed exponent. The fraction has the input sign and magnitude
    in [0.5, 1). Signed zero has exponent zero and preserves its sign.
    A nonfinite input produces a nonfinite fraction and an unspecified
    exponent.
  }];
  let arguments = (ins BIR_FloatLike:$input);
  let results = (outs BIR_FloatLike:$fraction, BitsLike:$exponent);
  let builders = [
    OpBuilder<(ins "::bir::Value":$input), [{
      build($_builder, $_state, input.getType(),
            ::bir::getIntSameWidth(input.getType()), input);
    }]>
  ];
  let assemblyFormat = "`(` $input `)` `:` type($input) attr-dict";
}

def BIR_Ldexp : BIR_Op<"ldexp", [NoMemoryEffect,
    PredOpTrait<"expected matching input and result types",
      CPred<"$input.getType() == $result.getType()">>,
    PredOpTrait<"expected one same-width signed exponent per element",
      CPred<"::bir::getIntSameWidth($input.getType()) == $exponent.getType()">>]> {
  let summary = "Scale each floating-point element by a power of two";
  let description = [{
    Multiply by two raised to the signed integer exponent, as in llvm.ldexp.
    Only the final value is rounded. The power of two need not itself be
    representable in the input format.
  }];
  let arguments = (ins BIR_FloatLike:$input, BitsLike:$exponent,
                       Optional<Bits<2>>:$roundingMode);
  let results = (outs BIR_FloatLike:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$input, "::bir::Value":$exponent,
                   CArg<"::bir::Value", "{}">:$roundingMode), [{
      build($_builder, $_state, input.getType(), input, exponent, roundingMode);
    }]>
  ];
  let assemblyFormat = [{
    `(` $input `,` $exponent (`,` $roundingMode^)? `)` `:` type($result) attr-dict
  }];
}

def BIR_Exp2 : BIR_UnaryFloatOp<"exp2"> {
  let summary = "Raise two to the power of each floating-point element";
}

def BIR_Exp2M1 : BIR_UnaryFloatOp<"exp2m1"> {
  let summary = "Compute two to the power x minus one without intermediate rounding";
}

def BIR_Log2 : BIR_UnaryFloatOp<"log2"> {
  let summary = "Compute the base-two logarithm";
}

def BIR_Log2P1 : BIR_UnaryFloatOp<"log2p1"> {
  let summary = "Compute log2(1 + x) without rounding the sum first";
}

def BIR_Atan2 : BIR_Op<"atan2", [NoMemoryEffect,
    PredOpTrait<"expected matching coordinates and result",
      CPred<"$y.getType() == $x.getType() && "
            "$y.getType() == $result.getType()">>]> {
  let summary = "Compute the signed angle from the positive x axis in radians";
  let description = [{
    As in math.atan2, use the signs of both coordinates to select the
    quadrant. The first operand is the y coordinate. The angle lies in
    the closed interval [-pi, pi].
  }];
  let arguments = (ins BIR_FloatLike:$y, BIR_FloatLike:$x,
                       Optional<Bits<2>>:$roundingMode);
  let results = (outs BIR_FloatLike:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$y, "::bir::Value":$x,
                   CArg<"::bir::Value", "{}">:$roundingMode), [{
      build($_builder, $_state, y.getType(), y, x, roundingMode);
    }]>
  ];
  let assemblyFormat = [{
    `(` $y `,` $x (`,` $roundingMode^)? `)` `:` type($result) attr-dict
  }];
}

def BIR_Cos : BIR_UnaryFloatOp<"cos"> {
  let summary = "Compute the cosine of an angle in radians";
}

def BIR_Sin : BIR_UnaryFloatOp<"sin"> {
  let summary = "Compute the sine of an angle in radians";
}

def BIR_Tan : BIR_UnaryFloatOp<"tan"> {
  let summary = "Compute the tangent of an angle in radians";
}

def BIR_Rsqrt : BIR_UnaryFloatOp<"rsqrt"> {
  let summary = "Compute the reciprocal square root of each element";
  let description = [{
    As in math.rsqrt, compute 1 / sqrt(x) as one operation. An architecture
    can specify the accuracy of the entire result without introducing an
    intermediate rounded square root.
  }];
}

def BIR_Sqrt : BIR_UnaryFloatOp<"sqrt"> {
  let summary = "Compute the square root of each floating-point element";
}

def BIR_Rint : BIR_UnaryFloatOp<"rint"> {
  let summary = "Round each floating-point element to an integral value";
  let description = [{
    Like llvm.rint, retain the input format and signal inexact for a finite
    non-integral input. The rounding direction follows the arithmetic ops.
    Preserve the sign of a zero result.
  }];
}

def BIR_NearbyInt : BIR_UnaryFloatOp<"nearbyint"> {
  let summary = "Round to an integral value without signaling inexact";
  let description = [{
    Return the same floating-point value as rint, with the inexact exception
    suppressed as in llvm.nearbyint. Other exceptions remain enabled.
  }];
}

def BIR_FMA : BIR_Op<"fma", [NoMemoryEffect, OneRoundingMode,
    PredOpTrait<"expected matching data operands and result",
      CPred<"$lhs.getType() == $rhs.getType() && "
            "$lhs.getType() == $addend.getType() && "
            "$lhs.getType() == $result.getType()">>]> {
  let results = (outs BIR_FloatLike:$result);
  let summary = "Multiply and add floating-point elements with a single rounding";
  let arguments = (ins BIR_FloatLike:$lhs, BIR_FloatLike:$rhs, BIR_FloatLike:$addend,
                       Optional<Bits<2>>:$roundingMode, BIR_UnitAttr:$dynamicRounding);
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs,
                   "::bir::Value":$addend, CArg<"::bir::Value", "{}">:$roundingMode), [{
      build($_builder, $_state, lhs.getType(), lhs, rhs, addend, roundingMode);
    }]>
  ];
  let assemblyFormat = [{
    `(` $lhs `,` $rhs `,` $addend (`,` $roundingMode^)? `)` `:` type($result) attr-dict
  }];
}

def BIR_IsFPClass : BIR_Op<"is_fpclass", [NoMemoryEffect,
    PredOpTrait<"expected one result bit per element",
      CPred<"$result.getType() == ::bir::getMaskType($input.getType())">>]> {
  let summary = "Test floating-point elements against a set of classes";
  let description = [{
    Return one bit per element, set when its representation belongs to any
    of the classes selected by the mask. The mask uses llvm.is.fpclass bit
    assignments. The test distinguishes the signs of zeros and the two
    kinds of NaNs without raising floating-point exceptions.
  }];
  let arguments = (ins BIR_FloatLike:$input, BIR_IntegerAttr:$bit);
  let results = (outs BitsLike:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$input, "::llvm::FPClassTest":$classes), [{
      build($_builder, $_state, ::bir::getMaskType(input.getType()), input,
            $_builder.getI32IntegerAttr(classes));
    }]>
  ];
  let assemblyFormat = "`(` $input `,` $bit `)` `:` type($result) attr-dict";
  let hasVerifier = 1;
}

class BIR_Compare<string mnemonic, string symbol, list<Trait> traits = [],
                  Type dataType = BitsLike>
    : BIR_InfixOp<mnemonic, symbol, 3,
                  !listconcat([SameTypeOperands, PredOpTrait<
                    "expected one result bit per element",
                    CPred<"$result.getType() == ::bir::getMaskType($lhs.getType())">>],
                    traits), [{}], [{
    static ::bir::Type getAsmResultType(::bir::Type operand) {
      return ::bir::getMaskType(operand);
    }
  }]> {
  let arguments = (ins dataType:$lhs, dataType:$rhs);
  let results = (outs BitsLike:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs), [{
      build($_builder, $_state, ::bir::getMaskType(lhs.getType()), lhs, rhs);
    }]>
  ];
}

def BIR_Eq : BIR_Compare<"eq", "==", [Commutative], BIR_Numeric> {
  let summary = "Compare two numeric values for equality";
  let description = [{
    Floating-point equality is ordered. The two signed zeros compare equal.
    A NaN compares unequal even to itself.
  }];
}

def BIR_Lt : BIR_Compare<"lt", "<", [FlagsInterface, SupportedFlagWrite],
                         BIR_FloatLike> {
  let summary = "Test whether the left floating-point operand is smaller";
  let description = [{ The result is false when either operand is a NaN. }];
  let arguments = (ins BIR_FloatLike:$lhs, BIR_FloatLike:$rhs,
                       OptionalAttr<FlagWriteAttrInterface>:$flags);
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs,
                   CArg<"::bir::FlagWriteAttrInterface", "{}">:$flags), [{
      build($_builder, $_state, ::bir::getMaskType(lhs.getType()), lhs, rhs, flags);
    }]>
  ];
}

def BIR_SLt : BIR_Compare<"slt", "s<", [SignedOperandsOpInterface]> {
  let summary = "Compare two signed integers";
}

def BIR_ULt : BIR_Compare<"ult", "u<", [UnsignedOperandsOpInterface]> {
  let summary = "Compare two unsigned integers";
}

class BIR_Extend<string mnemonic, Trait interpretation>
    : BIR_Op<mnemonic, [interpretation, NoMemoryEffect,
    PredOpTrait<"expected the same shape and wider elements",
                CPred<"::bir::isIntegerExtension($input.getType(), $result.getType())">>]> {
  let arguments = (ins BitsLike:$input);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

def BIR_ZExt : BIR_Extend<"zext",
    UnsignedOperandsOpInterface> {
  let summary = "Zero-extend a bit string";
}

def BIR_SExt : BIR_Extend<"sext",
    SignedOperandsOpInterface> {
  let summary = "Sign-extend a bit string";
}

def BIR_Trunc : BIR_Op<"trunc", [NoMemoryEffect,
    PredOpTrait<"expected the same shape and narrower elements",
                CPred<"::bir::isIntegerExtension($result.getType(), $input.getType())">>]> {
  let summary = "Keep the low bits of each element";
  let arguments = (ins BitsLike:$input);
  let results = (outs BitsLike:$result);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

class BIR_CastOp<string mnemonic, Type from, Type to,
                 list<Trait> traits = []>
    : BIR_Op<mnemonic, !listconcat([NoMemoryEffect, PredOpTrait<
        "expected the same input and result shapes",
        CPred<"::bir::getMaskType($input.getType()) == "
              "::bir::getMaskType($result.getType())">>], traits)> {
  let arguments = (ins from:$input, Optional<Bits<2>>:$roundingMode);
  let results = (outs to:$result);
  let assemblyFormat = [{
    `(` $input (`,` $roundingMode^)? `)` `:` type($result) attr-dict
  }];
}

def BIR_ExtF : BIR_CastOp<"extf", BIR_FloatLike, BIR_FloatLike, [
    PredOpTrait<"expected wider floating-point elements",
      CPred<"::bir::isFloatExtension($input.getType(), $result.getType())">>]> {
  let summary = "Extend each floating-point element exactly";
  let arguments = (ins BIR_FloatLike:$input);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

def BIR_TruncF : BIR_CastOp<"truncf", BIR_FloatLike, BIR_FloatLike, [
    PredOpTrait<"expected narrower floating-point elements",
      CPred<"::bir::isFloatExtension($result.getType(), $input.getType())">>]> {
  let summary = "Round each element to a narrower floating-point format";
}

def BIR_SIToFP : BIR_CastOp<"sitofp", BitsLike, BIR_FloatLike> {
  let summary = "Convert signed integer elements to floating-point";
}

def BIR_UIToFP : BIR_CastOp<"uitofp", BitsLike, BIR_FloatLike> {
  let summary = "Convert unsigned integer elements to floating-point";
}

class BIR_FPToIntOp<string mnemonic>
    : BIR_CastOp<mnemonic, BIR_FloatLike, BitsLike> {
  let description = [{
    Round each element toward zero unless an explicit rounding direction
    is supplied. For a NaN or an out-of-range result, return the signed
    minimum for signed conversions and all ones for unsigned conversions.
  }];
}

def BIR_FPToSI : BIR_FPToIntOp<"fptosi"> {
  let summary = "Round floating-point elements to signed integers";
}

def BIR_FPToUI : BIR_FPToIntOp<"fptoui"> {
  let summary = "Round floating-point elements to unsigned integers";
}

class BIR_SaturatingFPToIntOp<string mnemonic>
    : BIR_CastOp<mnemonic, BIR_FloatLike, BitsLike> {
  let description = [{
    Round each element toward zero unless an explicit rounding direction
    is supplied. Clamp the rounded value to the destination range, including
    for infinities. A NaN converts to zero. With no rounding operand this
    follows LLVM's saturating floating-point to integer conversions.
  }];
}

def BIR_FPToSISat : BIR_SaturatingFPToIntOp<"fptosi_sat"> {
  let summary = "Convert to signed integers with saturation";
}

def BIR_FPToUISat : BIR_SaturatingFPToIntOp<"fptoui_sat"> {
  let summary = "Convert to unsigned integers with saturation";
}

def BIR_Bitcast : BIR_Op<"bitcast", [NoMemoryEffect,
    PredOpTrait<"input and result must have the same bit width",
      CPred<"::bir::haveSameBitWidth($input.getType(), $result.getType())">>]> {
  let summary = "Reinterpret bits with element zero in the low bits";
  let arguments = (ins BIR_Numeric:$input);
  let results = (outs BIR_Numeric:$result);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

def BIR_Select : BIR_Op<"select", [NoMemoryEffect,
    PredOpTrait<"alternatives must have the result type",
      CPred<"$trueValue.getType() == $result.getType() && "
            "$falseValue.getType() == $result.getType()">>,
    PredOpTrait<"expected one condition bit per element",
      CPred<"$condition.getType() == ::bir::getMaskType($result.getType())">>]> {
  let summary = "Select between two values elementwise";
  let arguments = (ins BIR_Numeric:$condition, BIR_Numeric:$trueValue, BIR_Numeric:$falseValue);
  let results = (outs BIR_Numeric:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$condition, "::bir::Value":$trueValue,
                   "::bir::Value":$falseValue), [{
      build($_builder, $_state, trueValue.getType(), condition, trueValue, falseValue);
    }]>
  ];
  let assemblyFormat = [{
    `(` $condition `,` $trueValue `,` $falseValue `)` `:` type($result) attr-dict
  }];
}

def BIR_Barrier : BIR_Op<"barrier", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Order memory accesses or instruction execution";
  let description = [{
    Loads and stores select the accesses ordered across this point.
    Execution waits for prior local instructions to complete. Fetch
    synchronizes subsequent instruction fetches with earlier writes.
    Persistence waits for outstanding commits and reports their failures.
    Conservatively order memory until an analysis uses the finer scope.
  }];
  let arguments = (ins BIR_UnitAttr:$loads, BIR_UnitAttr:$stores,
                       BIR_UnitAttr:$execution, BIR_UnitAttr:$fetch,
                       BIR_UnitAttr:$persistence);
  let assemblyFormat = "attr-dict";
  let hasVerifier = 1;
}

def BIR_Nop : BIR_Op<"nop", [NoMemoryEffect]> {
  let summary = "Preserve an instruction location without changing state";
  let arguments = (ins BIR_UnitAttr:$spin);
  let assemblyFormat = "attr-dict";
}

def BIR_Trap : BIR_Op<"trap", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Raise the target exception identified by the given code";
  let arguments = (ins AnyBits:$code);
  let assemblyFormat = "$code attr-dict";
}

def BIR_Call : BIR_Op<"call", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Call the function at the target address";
  let description = [{
    The target is the expression evaluated at the call site. The architecture
    determines where the return address is saved and how to resume execution.
  }];
  let arguments = (ins AnyBits:$target);
  let assemblyFormat = "$target attr-dict";
}

def BIR_Jump : BIR_Op<"jump", [NoMemoryEffect,
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Transfer control to a target address";
  let arguments = (ins AnyBits:$target);
  let assemblyFormat = "$target attr-dict";
}

def BIR_Return : BIR_Op<"return", [NoMemoryEffect,
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Return to the caller with an optional result";
  let description = [{
    The optional value is the result supplied to the caller. The architecture
    determines the continuation and any implicit stack adjustment.
  }];
  let arguments = (ins Optional<AnyValue>:$value);
  let assemblyFormat = "($value^)? attr-dict";
}

#endif // BIR_IR_BUILTINOPS_TD
