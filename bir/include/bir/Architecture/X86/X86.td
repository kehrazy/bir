//===- X86.td - X86 architecture ---------------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/Architecture/ArchitectureBase.td"

def X86 : Architecture<"x86"> {
  let summary = "X86";
  let aliases = ["mode"];
  let options = [
    Option<"mode", "mode", "::bir::x86::Mode", "", "Machine mode",
           "::bir::x86::getModeValues()">,
    Option<"microcodeUpdate", "microcode-update", "bool", "true",
           "CPUID may update IA32_BIOS_SIGN_ID">
  ];
}
