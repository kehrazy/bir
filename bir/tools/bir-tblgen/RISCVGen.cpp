//===- RISCVGen.cpp - RISC-V extension requirements -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "mlir/TableGen/EnumInfo.h"
#include "mlir/TableGen/GenInfo.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using llvm::Record;
using llvm::RecordKeeper;
using mlir::tblgen::EnumCase;
using mlir::tblgen::EnumInfo;

/// As in MLIR's SPIR-V capability generator, emit just the direct edges.
/// The architecture computes the closure for the selected ISA.
static bool emitExtensionInfo(const RecordKeeper &records, raw_ostream &os) {
  const Record *def = records.getDef("Extension");
  if (!def || !def->isSubClassOf("EnumInfo"))
    llvm::PrintFatalError("expected an Extension enum");
  llvm::emitSourceFileHeader("RISC-V extension requirements", os, records);
  os << "static ExtensionInfo getExtensionInfo(Extension ext) {\n"
        "  switch (ext) {\n";
  for (const EnumCase &enumerant : EnumInfo(def).getAllCases()) {
    const Record &ext = enumerant.getDef();
    if (!ext.isSubClassOf("RISCVExtension"))
      llvm::PrintFatalError(ext.getLoc(), "expected a RISCVExtension");
    auto implied = ext.getValueAsListOfDefs("implies");
    os << "  case Extension::" << enumerant.getSymbol() << ": {\n";
    if (!implied.empty()) {
      os << "    static constexpr Extension implies[] = {";
      llvm::interleaveComma(implied, os, [&](const Record *dep) {
        os << "Extension::" << EnumCase(dep).getSymbol();
      });
      os << "};\n";
    }
    os << "    return {{" << ext.getValueAsInt("majorVersion") << ", "
       << ext.getValueAsInt("minorVersion") << "}, "
       << (ext.getValueAsBit("experimental") ? "true" : "false") << ", "
       << ext.getValueAsInt("minVLen") << ", "
       << (implied.empty() ? "{}" : "implies") << "};\n  }\n";
  }
  os << "  }\n  llvm_unreachable(\"invalid RISC-V extension\");\n}\n";
  return false;
}

static GenRegistration genRISCVISA("gen-riscv-isa",
                                   "Generate RISC-V extension requirements",
                                   emitExtensionInfo);
