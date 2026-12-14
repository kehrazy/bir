//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/Architecture/X86/X86Architecture.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/Parser/Parser.h"
#include "bir/Tools/bir-opt/BirOptMain.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"

using namespace bir;
namespace cl = llvm::cl;

namespace {
enum class Arch { None, X86, RISCV, Python };
cl::opt<Arch>
    architecture("arch", cl::desc("Architecture providing named inputs"),
                 cl::values(clEnumValN(Arch::X86, "x86", "X86"),
                            clEnumValN(Arch::RISCV, "riscv", "RISC-V"),
                            clEnumValN(Arch::Python, "python", "Python")));
cl::opt<x86::Mode> mode(
    "mode", cl::desc("X86 machine mode"),
    cl::values(
        clEnumValN(x86::Mode::Long64, "long64", "64-bit"),
        clEnumValN(x86::Mode::Compat32, "compat32", "32-bit compatibility"),
        clEnumValN(x86::Mode::Compat16, "compat16", "16-bit compatibility"),
        clEnumValN(x86::Mode::Legacy32, "legacy32", "32-bit protected"),
        clEnumValN(x86::Mode::Legacy16, "legacy16", "16-bit protected"),
        clEnumValN(x86::Mode::Real32, "real32", "32-bit real"),
        clEnumValN(x86::Mode::Real16, "real16", "16-bit real")));
} // namespace

static LogicalResult configure(ParserConfig &config) {
  config.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"
      >();
  config.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"
      >();
  config.addOperations<
#define GET_OP_LIST
#include "bir/Architecture/X86/IL/X86Ops.cpp.inc"
      >();
  config.addAttributes<
#define GET_ATTRDEF_LIST
#include "bir/Architecture/X86/IL/X86Attributes.cpp.inc"
      >();
  config.addOperations<
#define GET_OP_LIST
#include "bir/Architecture/Python/IL/PythonOps.cpp.inc"
      >();
  config.addTypes<
#define GET_TYPEDEF_LIST
#include "bir/Architecture/Python/IL/PythonTypes.cpp.inc"
      >();
  BIRContext *ctx = config.getContext();
  if (architecture != Arch::X86 && mode.getNumOccurrences()) {
    llvm::errs() << "--mode requires --arch=x86\n";
    return failure();
  }
  switch (architecture) {
  case Arch::None:
    break;
  case Arch::X86: {
    if (!mode.getNumOccurrences()) {
      llvm::errs() << "--arch=x86 requires --mode\n";
      return failure();
    }
    auto *arch = ctx->getOrLoadArchitecture<X86>(mode.getValue());
    config.setInputResolver(
        [arch](StringRef name) { return arch->lookupInput(name); });
    break;
  }
  case Arch::RISCV: {
    auto *arch = ctx->getOrLoadArchitecture<RISCV>();
    config.setInputResolver([arch](StringRef name) -> Value {
      unsigned index;
      if (!name.consume_front("x") || name.getAsInteger(10, index) ||
          index >= 32)
        return {};
      return arch->getX(index);
    });
    break;
  }
  case Arch::Python: {
    auto *arch = ctx->getOrLoadArchitecture<Python>();
    config.setInputResolver(
        [arch](StringRef name) { return arch->createLocal(name); });
    break;
  }
  }
  return success();
}

int main(int argc, char **argv) {
  return failed(BirOptMain(argc, argv, "BIR optimizer driver\n", configure));
}
