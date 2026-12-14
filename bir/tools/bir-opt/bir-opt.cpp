//===- bir-opt.cpp - BIR optimizer driver ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/Parser/Parser.h"
#include "bir/Tools/bir-opt/BirOptMain.h"

using namespace bir;

static LogicalResult configure(ParserConfig &config) {
  config.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/SCF/IR/SCFOps.cpp.inc"
      >();
  config.addOperations<
#define GET_OP_LIST
#include "bir/Dialect/Vector/IR/VectorOps.cpp.inc"
      >();
  return success();
}

int main(int argc, char **argv) {
  return failed(BirOptMain(argc, argv, "BIR optimizer driver\n", configure));
}
