//===- BuiltinOps.td - Built-in expressions ----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINOPS_TD
#define BIR_IR_BUILTINOPS_TD

include "bir/IR/OpBase.td"

def BIR_Unknown : BIR_Op<"unknown"> {
  let summary = "A value whose origin is unknown";
  let results = (outs AnyValue:$value);
}

def BIR_Constant : BIR_Op<"constant", [ConstantLike,
    PredOpTrait<"value must have the result type",
                CPred<"$value.getType() == $result.getType()">>]> {
  let summary = "An integer constant";
  let arguments = (ins ConfinedProp<Property<"::bir::IntegerAttr">,
      CPred<"static_cast<bool>($_self)">, "integer value">:$value);
  let results = (outs AnyBits:$result);
  let builders = [
    OpBuilder<(ins "::bir::IntegerAttr":$value), [{
      build($_builder, $_state, value.getType(), value);
    }]>,
    OpBuilder<(ins "::bir::Type":$type, "int64_t":$value), [{
      build($_builder, $_state, type, $_builder.getIntegerAttr(type, value));
    }]>
  ];
}

def BIR_Place : BIR_Op<"place"> {
  let summary = "A named location";
  let arguments = (ins ConfinedProp<Property<"::bir::StringAttr">,
      CPred<"$_self && $_self.getContext() == $_insn.getContext() && "
            "!$_self.getValue().empty()">, "non-empty name">:$name);
  let results = (outs AnyPlace:$result);
  let builders = [
    OpBuilder<(ins "::bir::Type":$elementType, "::llvm::StringRef":$name), [{
      build($_builder, $_state, ::bir::PlaceType::get(elementType),
            $_builder.getStringAttr(name));
    }]>
  ];
}

def BIR_Read : BIR_Op<"read", [
    PredOpTrait<"result must have the element type of the location",
                CPred<"::llvm::cast<::bir::PlaceType>($place.getType())"
                      ".getElementType() == $result.getType()">>]> {
  let summary = "Read the current contents of a location";
  let arguments = (ins AnyPlace:$place);
  let results = (outs AnyValue:$result);
  let builders = [
    OpBuilder<(ins "::bir::TypedValue<::bir::PlaceType>":$place), [{
      build($_builder, $_state, place.getType().getElementType(), place);
    }]>
  ];
}

def BIR_Assign : BIR_Op<"assign", [
    PredOpTrait<"source must have the element type of the destination",
                CPred<"::llvm::cast<::bir::PlaceType>($destination.getType())"
                      ".getElementType() == $source.getType()">>]> {
  let summary = "Write the source expression to the destination";
  let arguments = (ins AnyPlace:$destination, AnyValue:$source);
}

class BIR_BinaryOp<string mnemonic, list<Trait> traits = []>
    : BIR_Op<mnemonic, !listconcat([SameOperandsAndResultType], traits)> {
  let arguments = (ins AnyBits:$lhs, AnyBits:$rhs);
  let results = (outs AnyBits:$result);
}

def BIR_Add : BIR_BinaryOp<"add", [Commutative]> {
  let summary = "Add modulo the result width";
}

def BIR_Sub : BIR_BinaryOp<"sub"> {
  let summary = "Subtract modulo the result width";
}

def BIR_Mul : BIR_BinaryOp<"mul", [Commutative]> {
  let summary = "Multiply modulo the result width";
}

#endif // BIR_IR_BUILTINOPS_TD
