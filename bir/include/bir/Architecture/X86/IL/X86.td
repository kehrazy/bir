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

foreach flag = ["CF", "PF", "AF", "ZF", "SF", "OF", "TF", "IF", "DF",
                "IOPL", "NT", "RF", "VM", "AC", "VIF", "VIP", "ID",
                "FC0", "FC1", "FC2", "FC3"] in
  def X86_#flag : X86_Flag<flag, !tolower(flag)>;

class X86_Condition<string name, string cc> : AttrDef<X86, name> {
  let mnemonic = cc;
}

def X86_Equal : X86_Condition<"Equal", "e">;
def X86_Below : X86_Condition<"Below", "b">;
def X86_Less : X86_Condition<"Less", "l">;

def X86_Flags : AttrDef<X86, "Flags", [
    DeclareAttrInterfaceMethods<FlagWriteAttrInterface,
        ["getReadFlags", "getUndefinedFlags", "isConditional"]>]> {
  let mnemonic = "flags";
  let summary = "Flag effects of one decoded X86 instruction";
  let parameters = (ins
      ArrayRefParameter<"::bir::Attribute">:$readFlags,
      ArrayRefParameter<"::bir::Attribute">:$writtenFlags,
      ArrayRefParameter<"::bir::Attribute">:$undefinedFlags,
      "bool":$conditional);
  let hasCustomAssemblyFormat = 1;
}

//===----------------------------------------------------------------------===//
// System instructions
//===----------------------------------------------------------------------===//

def X86_CPUID : X86_Op<"cpuid", [NoMemoryEffect]> {
  let summary = "Query processor identification and feature information";
  let description = [{
    The values of EAX and ECX select the leaf and subleaf. The four results
    are the low 32 bits of EAX, EBX, ECX and EDX, in that order. Each result
    refers to the same query. The query has no data memory accesses and
    preserves the arithmetic flags.
  }];
  let arguments = (ins Bits<32>:$leaf, Bits<32>:$subleaf);
  let results = (outs Bits<32>:$eax, Bits<32>:$ebx,
                      Bits<32>:$ecx, Bits<32>:$edx);
  let hasCustomAssemblyFormat = 1;
}

#endif // BIR_ARCHITECTURE_X86_IL_X86_TD
