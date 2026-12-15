//===- RISCV.td - RISC-V architecture ----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/Architecture/ArchitectureBase.td"

def RISCV : Architecture<"riscv"> {
  let interfaces = [HasStackInterface, CallingConventionInterface, LiftingInterface,
                    StateEffectsInterface];
  let summary = "RISC-V";
  let cppNamespace = "::bir::riscv";
  let options = [
    Option<"isa", "isa", "std::string", [{ "rv64i" }],
           "Base ISA and extensions, e.g. rv32im or rv64imc">,
    Option<"privilege", "privilege", "::bir::riscv::Privilege",
      "::bir::riscv::Privilege::Unknown", "Current execution privilege for ECALL",
      [{::llvm::cl::values(
        clEnumValN(::bir::riscv::Privilege::Unknown, "unknown", "Unspecified (default)"),
        clEnumValN(::bir::riscv::Privilege::User, "u", "User"),
        clEnumValN(::bir::riscv::Privilege::Supervisor, "s", "Supervisor"),
        clEnumValN(::bir::riscv::Privilege::VirtualSupervisor, "vs", "Virtual supervisor"),
        clEnumValN(::bir::riscv::Privilege::Machine, "m", "Machine")
      )}]>,
    Option<"experimentalExtensions", "experimental-extensions", "bool", "false",
           "Accept draft extensions (require a version when specified by the draft)">
  ];
  let features = [
    Option<"abiNames", "abi-names", "bool", "false",
           "Print integer registers by ABI name (sp, ra, a0)">,
    Option<"vlen", "vlen", "unsigned", "0",
           "Vector register width in bits (unspecified by default)">
  ];
}
