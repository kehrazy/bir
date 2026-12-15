//===- ArchitectureBase.td - Architecture definitions ------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_ARCHITECTUREBASE_TD
#define BIR_ARCHITECTURE_ARCHITECTUREBASE_TD

include "bir/Interfaces/ArchitectureInterfaces.td"
include "mlir/Pass/PassBase.td"

// The record name identifies the C++ architecture. Each option uses the
// MLIR pass option schema. Qualify its spelling with the architecture's
// argument when exposing it on the tool command line.
class Architecture<string arg> {
  string argument = arg;
  string summary = "";
  string cppNamespace = "";
  list<ObjectInterface> interfaces = [];
  list<Option> options = [];

  // Scalar features belong to the architecture configuration. Emit a plain
  // Features struct and its FoldingSet profile for use without a CLI.
  list<Option> features = [];

  // Keep old unqualified spellings as hidden aliases during migration.
  list<string> aliases = [];
}

#endif // BIR_ARCHITECTURE_ARCHITECTUREBASE_TD
