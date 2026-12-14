//===- X86.td - X86 instructions ---------------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_IL_X86_TD
#define BIR_ARCHITECTURE_X86_IL_X86_TD

include "bir/IR/OpBase.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/FlagInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def X86 : Dialect {
  let name = "x86";
  let cppNamespace = "::bir::x86";
}

class X86_Op<string mnemonic, list<Trait> traits = []>
    : Op<X86, mnemonic, traits>;

//===----------------------------------------------------------------------===//
// Status flags and conditions
//===----------------------------------------------------------------------===//

class X86_Flag<string name, string flag> : AttrDef<X86, name> {
  let mnemonic = flag;
}

def X86_CF : X86_Flag<"CF", "cf">;
def X86_PF : X86_Flag<"PF", "pf">;
def X86_AF : X86_Flag<"AF", "af">;
def X86_ZF : X86_Flag<"ZF", "zf">;
def X86_SF : X86_Flag<"SF", "sf">;
def X86_OF : X86_Flag<"OF", "of">;

class X86_Condition<string name, string cc> : AttrDef<X86, name> {
  let mnemonic = cc;
}

def X86_Equal : X86_Condition<"Equal", "e">;
def X86_Below : X86_Condition<"Below", "b">;
def X86_Less : X86_Condition<"Less", "l">;

class X86_ArithmeticFlags<string name, string mnemonic>
    : FlagWriteAttr<X86, name, mnemonic,
                    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF],
                    "::bir::X86">;

def X86_AddFlags : X86_ArithmeticFlags<"AddFlags", "add_flags">;
def X86_SubFlags : X86_ArithmeticFlags<"SubFlags", "sub_flags">;

//===----------------------------------------------------------------------===//
// Integer arithmetic
//===----------------------------------------------------------------------===//

def X86_Int : AnyTypeOf<[Bits<8>, Bits<16>, Bits<32>, Bits<64>],
                        "8-, 16-, 32- or 64-bit integer", "::bir::IntegerType">;

class X86_ArithmeticOp<string mnemonic, AttrDef flagsAttr, list<Trait> traits>
    : X86_Op<mnemonic, traits> {
  let arguments = (ins X86_Int:$lhs, X86_Int:$rhs, flagsAttr:$flags);
  let builders = [
    OpBuilder<(ins "::bir::Value":$lhs, "::bir::Value":$rhs), [{
      build($_builder, $_state, lhs, rhs,
            }] # flagsAttr.cppType # [{::get($_builder.getContext()));
    }]>
  ];
}

def X86_Add : X86_ArithmeticOp<"add", X86_AddFlags,
                               [SameOperandsAndResultType, Commutative]> {
  let results = (outs X86_Int:$result);
}

def X86_Sub : X86_ArithmeticOp<"sub", X86_SubFlags,
                               [SameOperandsAndResultType]> {
  let results = (outs X86_Int:$result);
}

def X86_Cmp : X86_ArithmeticOp<"cmp", X86_SubFlags, [SameTypeOperands]> {
  let summary = "Set flags as for subtraction without producing the difference";
}

//===----------------------------------------------------------------------===//
// System and control flow
//===----------------------------------------------------------------------===//

def X86_CPUID : X86_Op<"cpuid", [
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>]> {
  let summary = "Query processor identification and feature information";
  let extraClassDefinition = [{
    void $_cppClass::getEffects(
        ::llvm::SmallVectorImpl<::bir::MemoryEffects::EffectInstance> &effects) {
      getContext()->getOrLoadArchitecture<::bir::X86>()->getEffects(*this, effects);
    }
  }];
}

def X86_Ret : X86_Op<"ret", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Return to the caller";
  let extraClassDefinition = [{
    ::bir::ControlFlow $_cppClass::getControlFlow() {
      return getContext()->getOrLoadArchitecture<::bir::X86>()->getControlFlow(*this);
    }
  }];
}

#endif // BIR_ARCHITECTURE_X86_IL_X86_TD
