//===- BirOptMain.h - BIR optimizer driver ----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_TOOLS_BIR_OPT_BIROPTMAIN_H
#define BIR_TOOLS_BIR_OPT_BIROPTMAIN_H

#include "bir/Support/LLVM.h"
#include <cstdlib>

namespace bir {
class ArchitectureRegistry;
class Block;
class DialectRegistry;
class ParserConfig;

using BirOptPass = LogicalResult (*)(Block &, const ParserConfig &);

/// Expose a block pass as a command-line option. Each occurrence appends
/// the pass to the pipeline in command-line order.
void registerBirOptPass(StringRef argument, StringRef description,
                        BirOptPass pass);

/// Run an optimizer driver with the caller's dialects and registered passes.
LogicalResult BirOptMain(int argc, char **argv, StringRef toolName,
                         DialectRegistry &registry,
                         const ArchitectureRegistry &architectures);

inline int asMainReturnCode(LogicalResult result) {
  return succeeded(result) ? EXIT_SUCCESS : EXIT_FAILURE;
}
} // namespace bir

#endif // BIR_TOOLS_BIR_OPT_BIROPTMAIN_H
