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

def X86_AllFlags : FlagWriteAttr<X86, "AllFlags", "all_flags",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]>;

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
