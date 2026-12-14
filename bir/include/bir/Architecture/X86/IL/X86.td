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
include "bir/Interfaces/SideEffectInterfaces.td"

def X86 : Dialect {
  let name = "x86";
  let cppNamespace = "::bir::x86";
}

class X86_Op<string mnemonic, list<Trait> traits = []>
    : Op<X86, mnemonic, traits>;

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
