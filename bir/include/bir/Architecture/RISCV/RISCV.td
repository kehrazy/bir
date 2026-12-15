//===- RISCV.td - RISC-V architecture ----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/Architecture/ArchitectureBase.td"

def RISCV : Architecture<"riscv"> {
  let summary = "RISC-V";
  let options = [
    Option<"isa", "isa", "std::string", [{ "rv64i" }],
           "Base ISA and extensions, e.g. rv32im or rv64imc">
  ];
}
