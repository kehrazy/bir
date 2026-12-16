//===- InitAllDialects.h - Dialect registration -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INITALLDIALECTS_H
#define BIR_INITALLDIALECTS_H

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "bir/Architecture/X86/IL/X86.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/DialectRegistry.h"

namespace bir {
/// Register the dialects available to BIR assembly tools.
inline void registerAllDialects(DialectRegistry &registry) {
  registerPythonDialect(registry);
  registerRISCVDialect(registry);
  registerSCFDialect(registry);
  registerVectorDialect(registry);
  registerX86Dialect(registry);
}
} // namespace bir

#endif // BIR_INITALLDIALECTS_H
