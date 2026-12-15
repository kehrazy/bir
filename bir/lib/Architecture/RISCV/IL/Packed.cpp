//===- Packed.cpp - RISC-V Packed operations ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "../RISCVExtension.h"

#define GET_RISCV_PACKED
#include "bir/Architecture/RISCV/RISCVDecoder.inc"
