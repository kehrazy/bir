//===- X86Options.h - X86 command-line options ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86OPTIONS_H
#define BIR_ARCHITECTURE_X86_X86OPTIONS_H

#include "bir/Architecture/X86/X86Architecture.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/Support/CommandLine.h"

namespace bir::x86 {
inline llvm::cl::ValuesClass getModeValues() {
  return llvm::cl::values(
      clEnumValN(Mode::Long64, "long64", "64-bit"),
      clEnumValN(Mode::Compat32, "compat32", "32-bit compatibility"),
      clEnumValN(Mode::Compat16, "compat16", "16-bit compatibility"),
      clEnumValN(Mode::Legacy32, "legacy32", "32-bit protected"),
      clEnumValN(Mode::Legacy16, "legacy16", "16-bit protected"),
      clEnumValN(Mode::Real32, "real32", "32-bit real"),
      clEnumValN(Mode::Real16, "real16", "16-bit real"));
}

struct Options : mlir::PassPipelineOptions<Options> {
  Option<Mode> mode{*this, "mode", llvm::cl::desc("X86 machine mode"),
                    getModeValues()};
  Option<bool> microcodeUpdate{
      *this, "microcode-update",
      llvm::cl::desc("CPUID may update IA32_BIOS_SIGN_ID"),
      llvm::cl::init(true)};
};

/// Keep the original standalone mode option for existing command lines.
inline llvm::cl::opt<Mode> &getModeOption() {
  static llvm::cl::opt<Mode> mode("mode", llvm::cl::Hidden,
                                  llvm::cl::desc("X86 machine mode"),
                                  getModeValues());
  return mode;
}
} // namespace bir::x86

namespace bir {
inline void registerX86Architecture() {
  x86::getModeOption();
  ArchitectureRegistration<x86::Options>(
      "x86", "X86",
      [](DialectRegistry &registry, Location loc,
         const x86::Options &options) -> LogicalResult {
        auto &mode = x86::getModeOption();
        if (mode.getNumOccurrences() && options.mode.hasValue())
          return emitError(loc, "X86 machine mode specified twice");
        if (!mode.getNumOccurrences() && !options.mode.hasValue())
          return emitError(loc, "--arch=x86 requires --mode");
        x86::Features features;
        features.microcodeUpdate = options.microcodeUpdate;
        registry.addArchitecture<X86>(
            options.mode.hasValue() ? options.mode.getValue() : mode.getValue(),
            features);
        return success();
      });
}
} // namespace bir

#endif // BIR_ARCHITECTURE_X86_X86OPTIONS_H
