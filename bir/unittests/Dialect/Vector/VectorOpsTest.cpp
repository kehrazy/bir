//===- VectorOpsTest.cpp - Vector operation tests -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(VectorOpsTest, Broadcast) {
  BIRContext ctx;
  ImplicitLocOpBuilder b(UnknownLoc::get(&ctx));
  auto type = b.getVectorType({4, 8}, b.getI32Type());
  auto broadcast = [&](Type source) {
    return verify(b.create<vector::Broadcast>(type, b.unknown(source)));
  };
  EXPECT_TRUE(succeeded(broadcast(b.getI32Type())));
  EXPECT_TRUE(succeeded(broadcast(b.getVectorType({8}, b.getI32Type()))));
  EXPECT_TRUE(succeeded(broadcast(b.getVectorType({4, 1}, b.getI32Type()))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(broadcast(b.getI16Type())));
  EXPECT_TRUE(failed(broadcast(b.getVectorType({4}, b.getI32Type()))));
  EXPECT_TRUE(failed(broadcast(b.getVectorType({1, 4, 8}, b.getI32Type()))));
}

TEST(VectorOpsTest, MaskedAccess) {
  BIRContext ctx;
  ImplicitLocOpBuilder b(UnknownLoc::get(&ctx));
  auto type = b.getVectorType({16}, b.getI32Type());
  auto address = b.unknown(b.getI64Type());
  auto ref = b.deref(type, address);
  auto mask = b.unknown(getMaskType(type));
  auto passThru = b.unknown(type);
  auto read = b.create<vector::MaskedLoad>(ref, mask, passThru);
  auto write = b.create<vector::MaskedStore>(ref, mask, read);
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(read.getType(), type);
  EXPECT_EQ(read.getPassThru(), passThru.getResult());
  EXPECT_EQ(read.getMask(), write.getMask());
  EXPECT_TRUE(cast<MemoryEffectOpInterface>(read.getInstruction())
                  .getEffectOnValue<MemoryEffects::Read>(ref.getResult()));
  EXPECT_TRUE(cast<MemoryEffectOpInterface>(write.getInstruction())
                  .getEffectOnValue<MemoryEffects::Write>(ref.getResult()));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  auto shortMask = b.unknown(b.getVectorType({8}, b.getI1Type()));
  EXPECT_TRUE(
      failed(verify(b.create<vector::MaskedLoad>(ref, shortMask, passThru))));
  EXPECT_TRUE(
      failed(verify(b.create<vector::MaskedLoad>(type, ref, mask, mask))));
  EXPECT_TRUE(failed(verify(b.create<vector::MaskedStore>(ref, mask, mask))));
  EXPECT_TRUE(
      failed(verify(b.create<vector::MaskedStore>(ref, passThru, read))));
}
} // namespace
