//===- OpBase.td - Instruction definitions -----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OPBASE_TD
#define BIR_IR_OPBASE_TD

include "mlir/IR/OpBase.td"

// ODS uses the dialect record to qualify mnemonics and C++ names. Instruction
// registration itself is per concrete type in the BIR context.
def BIR : Dialect {
  let name = "";
  let cppNamespace = "::bir";
}

class BIR_Op<string mnemonic, list<Trait> traits = []>
    : Op<BIR, mnemonic, traits>;

def AnyValue : Type<CPred<"true">, "any value", "::bir::Type">;

def AnyPlace : Type<CPred<"::llvm::isa<::bir::PlaceType>($_self)">,
                    "storage location", "::bir::PlaceType">;

def AnyBits : Type<CPred<"::llvm::isa<::bir::IntegerType>($_self)">,
                   "bit string", "::bir::IntegerType">;

class Bits<int width> : Type<
    And<[AnyBits.predicate,
         CPred<"::llvm::cast<::bir::IntegerType>($_self).getWidth() == "
               # width>]>,
    width # "-bit string", "::bir::IntegerType"> {
  let builderCall = "$_builder.getIntegerType(" # width # ")";
}

def SameOperandsAndResultType : NativeOpTrait<"SameOperandsAndResultType"> {
  let cppNamespace = "::bir::OpTrait";
}

#endif // BIR_IR_OPBASE_TD
