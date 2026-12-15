//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/bir-opt/BirOptMain.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"

using namespace bir;
namespace cl = llvm::cl;

namespace test {
void registerTestDialect(DialectRegistry &);
LogicalResult applyPatterns(Block &, BIRContext &);
LogicalResult checkUseLists(Block &);
} // namespace test

namespace {
enum class Arch { None, X86, RISCV, Python };
cl::opt<Arch>
    architecture("arch", cl::desc("Architecture providing named inputs"),
                 cl::values(clEnumValN(Arch::X86, "x86", "X86"),
                            clEnumValN(Arch::RISCV, "riscv", "RISC-V"),
                            clEnumValN(Arch::Python, "python", "Python")));
cl::opt<x86::Mode> mode("mode", cl::desc("X86 machine mode"),
                        x86::getModeValues());
} // namespace

static LogicalResult configure(DialectRegistry &registry) {
#ifdef BIR_INCLUDE_TESTS
  ::test::registerTestDialect(registry);
#endif
  registerSCFDialect(registry);
  registerVectorDialect(registry);
  registerX86Dialect(registry);
  registerPythonDialect(registry);

  if (architecture != Arch::X86 && mode.getNumOccurrences()) {
    llvm::errs() << "--mode requires --arch=x86\n";
    return failure();
  }
  switch (architecture) {
  case Arch::None:
    break;
  case Arch::X86:
    if (!mode.getNumOccurrences()) {
      llvm::errs() << "--arch=x86 requires --mode\n";
      return failure();
    }
    registry.addArchitecture<X86>(mode.getValue());
    break;
  case Arch::RISCV:
    registry.addArchitecture<RISCV>();
    break;
  case Arch::Python:
    registry.addArchitecture<Python>();
    break;
  }
  return success();
}

int main(int argc, char **argv) {
#ifdef BIR_INCLUDE_TESTS
  auto process = [](Block &block, BIRContext &context) {
    if (failed(test::applyPatterns(block, context)))
      return failure();
    return test::checkUseLists(block);
  };
#else
  auto process = nullptr;
#endif
  return failed(
      BirOptMain(argc, argv, "BIR optimizer driver\n", configure, process));
}
