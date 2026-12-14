//===- SCFOps.h - Structured control flow -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_DIALECT_SCF_IR_SCFOPS_H
#define BIR_DIALECT_SCF_IR_SCFOPS_H

#define GET_OP_CLASSES
#include "bir/Dialect/SCF/IR/SCFOps.h.inc"

namespace bir {
class DialectRegistry;
void registerSCFDialect(DialectRegistry &registry);
} // namespace bir

#endif // BIR_DIALECT_SCF_IR_SCFOPS_H
