//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/InitAllArchitectures.h"
#include "bir/InitAllDialects.h"
#include "bir/Tools/bir-opt/BirOptMain.h"

using namespace bir;

#ifdef BIR_INCLUDE_TESTS
namespace test {
void registerTestDialect(DialectRegistry &);
void registerAnalysisTestPasses();
void registerTestPatterns();
void registerUseListTestPasses();
} // namespace test

static void registerTestPasses() {
  test::registerAnalysisTestPasses();
  test::registerTestPatterns();
  test::registerUseListTestPasses();
}
#endif

int main(int argc, char **argv) {
  ArchitectureRegistry architectures("Architecture providing named inputs");
  registerAllArchitectures(architectures);
  DialectRegistry registry;
  registerAllDialects(registry);
#ifdef BIR_INCLUDE_TESTS
  registerTestPasses();
  test::registerTestDialect(registry);
#endif
  return asMainReturnCode(BirOptMain(
      argc, argv, "BIR modular optimizer driver\n", registry, architectures));
}
