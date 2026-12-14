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

TEST(VectorOpsTest, Step) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto step = [&](Type type) { return verify(vector::Step::create(b, type)); };
  EXPECT_TRUE(succeeded(step(b.getVectorType({256}, b.getI8Type()))));
  EXPECT_TRUE(succeeded(step(b.getVectorType({-1}, b.getI32Type()))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(step(b.getVectorType({8, 8}, b.getI16Type()))));
  EXPECT_TRUE(failed(step(b.getVectorType({4}, b.getF32Type()))));
  EXPECT_TRUE(failed(step(b.getVectorType({4}, b.getI4Type()))));
}

TEST(VectorOpsTest, Shuffle) {
  BIRContext ctx;
  ImplicitLocOpBuilder b(UnknownLoc::get(&ctx));
  auto a = b.unknown(b.getVectorType({2, 8}, b.getI16Type()));
  auto c = b.unknown(b.getVectorType({1, 8}, b.getI16Type()));
  auto shuffle =
      b.create<vector::Shuffle>(a, c, ArrayRef<int64_t>{2, 0, 2, -1});
  EXPECT_TRUE(succeeded(verify(shuffle)));
  EXPECT_EQ(shuffle.getType(), b.getVectorType({4, 8}, b.getI16Type()));
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({2, 0, 2, -1}));
  std::string pretty;
  llvm::raw_string_ostream(pretty) << shuffle;
  EXPECT_EQ(pretty,
            "(vector.shuffle(? : vector<2x8xi16>, ? : vector<1x8xi16>) : "
            "vector<4x8xi16> {mask = array<i64: 2, 0, 2, -1>})");
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  auto reject = [&](ArrayRef<int64_t> mask) {
    shuffle.setMaskAttr(b.getDenseI64ArrayAttr(mask));
    EXPECT_TRUE(failed(verify(shuffle)));
  };
  reject({3, 0, 1, 0});
  reject({0, -2, 1, 0});
  reject({1, 0});
  auto check = [&](VectorType type) {
    return verify(
        b.create<vector::Shuffle>(a, b.unknown(type), ArrayRef<int64_t>{0}));
  };
  EXPECT_TRUE(failed(check(b.getVectorType({1, 4}, b.getI16Type()))));
  EXPECT_TRUE(failed(check(b.getVectorType({-1, 8}, b.getI16Type()))));
  EXPECT_TRUE(failed(check(b.getVectorType({1, 8}, b.getI8Type()))));
}

TEST(VectorOpsTest, DynamicShuffle) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getVectorType({4, 2}, b.getI16Type()));
  Value y = b.unknown(b.getVectorType({8, 2}, b.getI16Type()));
  Value indices = b.unknown(b.getVectorType({6}, b.getI8Type()));
  auto shuffle = vector::Shuffle::create(b, x, y, indices);
  EXPECT_TRUE(succeeded(verify(shuffle)));
  EXPECT_FALSE(shuffle.getMask());
  EXPECT_EQ(shuffle.getIndices(), indices);
  EXPECT_EQ(shuffle.getType(), b.getVectorType({6, 2}, b.getI16Type()));
  std::string pretty;
  llvm::raw_string_ostream(pretty) << shuffle;
  EXPECT_EQ(pretty, "vector.shuffle(? : vector<4x2xi16>, ? : vector<8x2xi16>, "
                    "? : vector<6xi8>) : vector<6x2xi16>");
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  shuffle.setMaskAttr(b.getDenseI64ArrayAttr({0, 1, 2, 3, 4, 5}));
  EXPECT_TRUE(failed(verify(shuffle)));
  shuffle.removeMaskAttr();
  for (auto type : {b.getVectorType({6, 1}, b.getI32Type()),
                    b.getVectorType({6}, b.getF32Type()),
                    b.getVectorType({5}, b.getI32Type())}) {
    shuffle->setOperand(2, b.unknown(type));
    EXPECT_TRUE(failed(verify(shuffle)));
  }
  shuffle->eraseOperand(2);
  EXPECT_TRUE(failed(verify(shuffle)));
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
