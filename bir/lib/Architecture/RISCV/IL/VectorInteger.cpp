//===- VectorInteger.cpp - RISC-V Vector Integer operations ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "../RISCVExtension.h"

#define GET_RISCV_VECTORINTEGER
#include "bir/Architecture/RISCV/RISCVDecoder.inc"
