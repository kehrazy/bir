//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "bir/Architecture/RISCV/RISCVOptions.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/AsmState.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "bir/Tools/bir-opt/BirOptMain.h"

namespace bir {
#define GEN_ARCH_PYTHON
#include "bir/Architecture/Architectures.h.inc"
} // namespace bir

using namespace bir;

namespace test {
void registerTestDialect(DialectRegistry &);
LogicalResult applyPatterns(Block &, BIRContext &);
LogicalResult checkAnalysis(Block &, const ParserConfig &);
LogicalResult checkUseLists(Block &);
} // namespace test

int main(int argc, char **argv) {
  registerX86Architecture();
  registerRISCVArchitecture();
  registerPythonArchitecture();
  ArchitectureCLParser architecture("arch",
                                    "Architecture providing named inputs");
  auto configure = [&](DialectRegistry &registry,
                       Location loc) -> LogicalResult {
#ifdef BIR_INCLUDE_TESTS
    ::test::registerTestDialect(registry);
#endif
    registerSCFDialect(registry);
    registerVectorDialect(registry);
    registerRISCVDialect(registry);
    registerX86Dialect(registry);
    registerPythonDialect(registry);
    return architecture.addToRegistry(registry, loc);
  };
#ifdef BIR_INCLUDE_TESTS
  auto process = [](Block &block, const ParserConfig &config) {
    if (failed(test::applyPatterns(block, *config.getContext())) ||
        failed(test::checkAnalysis(block, config)))
      return failure();
    return test::checkUseLists(block);
  };
#else
  auto process = nullptr;
#endif
  return failed(
      BirOptMain(argc, argv, "BIR optimizer driver\n", configure, process));
}
