//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/RISCVOptions.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "bir/Tools/bir-opt/BirOptMain.h"

using namespace bir;

namespace test {
void registerTestDialect(DialectRegistry &);
LogicalResult applyPatterns(Block &, BIRContext &);
LogicalResult checkUseLists(Block &);
} // namespace test

int main(int argc, char **argv) {
  registerX86Architecture();
  registerRISCVArchitecture();
  ArchitectureRegistration<>("python", "Python bytecode",
                             [](DialectRegistry &registry, Location,
                                const mlir::EmptyPipelineOptions &) {
                               registry.addArchitecture<Python>();
                               return success();
                             });
  ArchitectureCLParser architecture("", "Available architectures");
  auto configure = [&](DialectRegistry &registry,
                       Location loc) -> LogicalResult {
#ifdef BIR_INCLUDE_TESTS
    ::test::registerTestDialect(registry);
#endif
    registerSCFDialect(registry);
    registerVectorDialect(registry);
    registerX86Dialect(registry);
    registerPythonDialect(registry);
    if (!architecture.contains("x86") &&
        x86::getModeOption().getNumOccurrences())
      return emitError(loc, "--mode requires --arch=x86");
    return architecture.addToRegistry(registry, loc);
  };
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
