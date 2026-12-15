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
#include "llvm/ADT/STLFunctionalExtras.h"

namespace bir {
class Block;
class DialectRegistry;
class Location;
class ParserConfig;

/// Run the assembly driver, using the registry for each input chunk. The
/// optional callback runs once per successfully parsed chunk, before printing
/// or checking the round trip. Diagnostics remain attached to that chunk.
LogicalResult BirOptMain(
    int argc, char **argv, StringRef toolName,
    llvm::function_ref<LogicalResult(DialectRegistry &, Location)> configure,
    llvm::function_ref<LogicalResult(Block &, const ParserConfig &)> process =
        {});
} // namespace bir

#endif // BIR_TOOLS_BIR_OPT_BIROPTMAIN_H
