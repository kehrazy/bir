//===- X86.td - X86 architecture ---------------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/Architecture/ArchitectureBase.td"

def X86 : Architecture<"x86"> {
  let interfaces = [HasStackInterface, StorageAliasInterface, CallingConventionInterface];
  let summary = "X86";
  let cppNamespace = "::bir::x86";
  let aliases = ["mode"];
  let options = [
    Option<"mode", "mode", "::bir::x86::Mode", "", "Machine mode",
      [{::llvm::cl::values(
        clEnumValN(::bir::x86::Mode::Long64, "long64", "64-bit"),
        clEnumValN(::bir::x86::Mode::Compat32, "compat32", "32-bit compatibility"),
        clEnumValN(::bir::x86::Mode::Compat16, "compat16", "16-bit compatibility"),
        clEnumValN(::bir::x86::Mode::Legacy32, "legacy32", "32-bit protected"),
        clEnumValN(::bir::x86::Mode::Legacy16, "legacy16", "16-bit protected"),
        clEnumValN(::bir::x86::Mode::Real32, "real32", "32-bit real"),
        clEnumValN(::bir::x86::Mode::Real16, "real16", "16-bit real")
      )}]>,
    Option<"abi", "abi", "::bir::x86::ABI", "::bir::x86::ABI::Unknown",
           "Calling convention for argument recovery",
      [{::llvm::cl::values(
        clEnumValN(::bir::x86::ABI::Unknown, "unknown", "Unspecified (default)"),
        clEnumValN(::bir::x86::ABI::SysV, "sysv", "System V AMD64"),
        clEnumValN(::bir::x86::ABI::Win64, "win64", "Microsoft x64")
      )}]>
  ];
  let features = [
    Option<"lzcnt", "lzcnt", "bool", "true", "Decode F3 BSR as LZCNT">,
    Option<"tzcnt", "tzcnt", "bool", "true", "Decode F3 BSF as TZCNT">,
    Option<"prefetchIT", "prefetchit", "bool", "true",
           "Recognize instruction prefetch hints">,
    Option<"movrs", "movrs", "bool", "true",
           "Recognize the PREFETCHRST2 read-shared hint">,
    Option<"cldemote", "cldemote", "bool", "true",
           "Recognize the CLDEMOTE cache hint">,
    Option<"wbnoinvd", "wbnoinvd", "bool", "true",
           "Decode F3 WBINVD as WBNOINVD">,
    Option<"pause", "pause", "bool", "true", "Decode F3 NOP as PAUSE">,
    Option<"microcodeUpdate", "microcode-update", "bool", "true",
           "CPUID may update IA32_BIOS_SIGN_ID">,
    Option<"cacheLineBytes", "cache-line-bytes", "unsigned", "64",
           "Cache line size in bytes (power of two, 8 to 1024)">,
    Option<"mpx", "mpx", "bool", "true",
           "Recognize MPX bounds instructions">,
    Option<"mawau", "mawau", "unsigned", "0",
           "Extra address bits for user MPX directory lookups (0 to 16)">,
    Option<"cet", "cet", "bool", "true",
           "Recognize the ENDBR and RDSSP forms of reserved NOPs">,
    Option<"ibhf", "ibhf", "bool", "true",
           "Recognize the indirect branch history fence">,
    Option<"physicalAddressBits", "physical-address-bits", "unsigned", "52",
           "Physical address width including any encryption bit (12 to 64)">,
    Option<"keyRestrictions", "key-restrictions", "unsigned", "7",
           "Supported Key Locker restriction bits (mask 0x7)">,
    Option<"wrappingKeyControls", "wrapping-key-controls", "unsigned", "3",
           "Supported LOADIWKEY control bits (mask 0x3)">
  ];
}
