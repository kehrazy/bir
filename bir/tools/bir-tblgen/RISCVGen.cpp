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

static const Record *getExtensionEnum(const RecordKeeper &records) {
  const Record *def = records.getDef("Extension");
  if (!def || !def->isSubClassOf("EnumInfo"))
    llvm::PrintFatalError("expected an Extension enum");
  return def;
}

/// As in MLIR's SPIR-V capability generator, emit just the direct edges.
/// The architecture computes the closure for the selected ISA.
static bool emitExtensionInfo(const RecordKeeper &records, raw_ostream &os) {
  const Record *def = getExtensionEnum(records);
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

/// Export the same dependency edges to the opcode generator. Each line
/// names one extension followed by its direct prerequisites.
static bool emitExtensionDependencies(const RecordKeeper &records,
                                      raw_ostream &os) {
  for (const EnumCase &ext :
       EnumInfo(getExtensionEnum(records)).getAllCases()) {
    os << ext.getSymbol().lower();
    for (const Record *dep : ext.getDef().getValueAsListOfDefs("implies"))
      os << ' ' << EnumCase(dep).getSymbol().lower();
    os << '\n';
  }
  return false;
}

static GenRegistration genDependencies("gen-riscv-extension-deps",
                                       "Generate RISC-V decoder prerequisites",
                                       emitExtensionDependencies);
