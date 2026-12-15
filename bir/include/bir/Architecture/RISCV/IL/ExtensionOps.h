//===- ExtensionOps.h - Generated RISC-V extension operations ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_EXTENSIONOPS_H
#define BIR_ARCHITECTURE_RISCV_IL_EXTENSIONOPS_H

#include "bir/Architecture/RISCV/IL/RISCV.h"

// Keep the extension classes out of translation units that only need
// architecture registration or the shared scalar operations.
#define GET_RISCV_EXTENSION_OPS
#include "bir/Architecture/RISCV/RISCVDecoder.inc"

#endif // BIR_ARCHITECTURE_RISCV_IL_EXTENSIONOPS_H
