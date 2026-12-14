//===- TestArchitecture.h - Architecture for IR tests -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_UNITTESTS_IR_TESTARCHITECTURE_H
#define BIR_UNITTESTS_IR_TESTARCHITECTURE_H

#include "bir/IR/Architecture.h"
#include "bir/IR/BuiltinTypes.h"

namespace bir::test {
class TestArchitecture : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestArchitecture)

  explicit TestArchitecture(BIRContext *ctx)
      : Architecture("test", ctx, TypeID::get<TestArchitecture>()),
        a(addValue("a", IntegerType::get(ctx, 32))),
        b(addValue("b", IntegerType::get(ctx, 32))),
        esp(addValue("esp", IntegerType::get(ctx, 32))),
        wide(addValue("wide", IntegerType::get(ctx, 64))) {}

  Value a, b, esp, wide;
};
} // namespace bir::test

#endif // BIR_UNITTESTS_IR_TESTARCHITECTURE_H
