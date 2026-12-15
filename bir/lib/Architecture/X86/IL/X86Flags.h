//===- X86Flags.h - X86 flag expressions ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_X86_IL_X86FLAGS_H
#define BIR_LIB_ARCHITECTURE_X86_IL_X86FLAGS_H

#include "bir/IR/Builders.h"

namespace bir::x86 {
FlagWriteAttrInterface getPoppedFlags(BIRContext *ctx, unsigned width);
Value extractFlag(OpBuilder &b, Value bits, Attribute flag);
FailureOr<Value> buildCondition(OpBuilder &b, Attribute condition,
                                llvm::function_ref<Value(Attribute)> read);
Value getShiftFlag(OpBuilder &b, Instruction *shift, Attribute flag);
FailureOr<Value> buildArithmeticCondition(OpBuilder &b, Instruction *producer,
                                          Attribute condition);
bool isDoubleShift(Instruction *shift);
Value getDoubleShiftResult(OpBuilder &b, Instruction *shift);
} // namespace bir::x86

#endif // BIR_LIB_ARCHITECTURE_X86_IL_X86FLAGS_H
