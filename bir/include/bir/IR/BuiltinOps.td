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

def BIR_Assign : BIR_Op<"assign", [SameTypeOperands]> {
  let summary = "Write the source expression to the destination";
  let arguments = (ins AnyValue:$destination, AnyValue:$source);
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
