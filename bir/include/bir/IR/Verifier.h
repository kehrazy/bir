//===- Verifier.h - Expression verifier -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_VERIFIER_H
#define BIR_IR_VERIFIER_H

#include "bir/Support/LLVM.h"

namespace bir {
class Instruction;

/// Verify this instruction and its nested expressions. If `verifyRecursively`
/// is false, assume the operands have already been verified.
LogicalResult verify(Instruction *inst, bool verifyRecursively = true);
} // namespace bir

#endif // BIR_IR_VERIFIER_H
