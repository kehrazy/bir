//===- TestOps.td - Interface test operations --------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/IR/OpBase.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"
include "bir/Interfaces/FlagInterfaces.td"

def Native : Dialect {
  let name = "native";
  let cppNamespace = "::bir::test::native";
}

class Native_Attr<string name, string attrMnemonic> : AttrDef<Native, name> {
  let mnemonic = attrMnemonic;
}

def Native_Negative : Native_Attr<"Negative", "negative">;
def Native_Overflow : Native_Attr<"Overflow", "overflow">;
def Native_Zero : Native_Attr<"Zero", "zero">;
def Native_SignedLess : Native_Attr<"SignedLess", "signed_less">;
def Native_SubFlags : FlagWriteAttr<Native, "SubFlags", "sub_flags",
    [Native_Negative, Native_Overflow, Native_Zero]>;

let cppNamespace = "::bir::test" in {
  def Test_Halt : BIR_Op<"test.halt", [
    DeclareOpInterfaceMethods<ControlFlowInterface>
  ]>;
  def Test_Repeat : BIR_Op<"test.repeat">;
  def Test_Ranges : BIR_Op<"test.ranges"> {
    let arguments = (ins AnyValue:$head, Variadic<Bits<8>>:$tail);
    let results = (outs Variadic<Bits<32>>:$outputs);
  }
  def Test_Maybe : BIR_Op<"test.maybe"> {
    let arguments = (ins Optional<Bits<8>>:$input);
    let results = (outs Optional<Bits<32>>:$output);
  }
  def Test_Annotated : BIR_Op<"test.annotated"> {
    let arguments = (ins BIR_StringAttr:$kind, OptionalAttr<BIR_IntegerAttr>:$index);
  }
}

def StateResource : Resource<"::bir::test::StateResource">;

let cppNamespace = "::bir::test" in {
  def Test_WriteState : BIR_Op<"test.write_state"> {
    let arguments = (ins Arg<AnyValue, "", [MemWrite<StateResource>]>:$target);
  }
  def Test_Copy : BIR_Op<"test.copy", [MemoryEffects<[MemRead]>]> {
    let arguments = (ins Arg<Variadic<AnyValue>, "", [MemRead]>:$sources);
    let results = (outs Res<AnyValue, "", [MemWriteAt<1, FullEffect>]>:$dest);
  }
}

let cppNamespace = "::bir::test::native" in {
  def Native_CPUID : BIR_Op<"native.cpuid", [NoMemoryEffect]>;
  def Native_Write : BIR_Op<"native.write"> {
    let arguments = (ins Arg<AnyValue, "", [MemWrite]>:$destination);
  }
}

let cppNamespace = "::bir::test::bytecode" in {
  def Bytecode_ReadLocal : BIR_Op<"bytecode.read_local"> {
    let arguments = (ins Arg<AnyValue, "", [MemRead]>:$local);
  }
}
