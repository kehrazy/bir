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
class ParserConfig;

/// Run the assembly driver, configuring a fresh context for each input chunk.
LogicalResult
BirOptMain(int argc, char **argv, StringRef toolName,
           llvm::function_ref<LogicalResult(ParserConfig &)> configure);
} // namespace bir

#endif // BIR_TOOLS_BIR_OPT_BIROPTMAIN_H
