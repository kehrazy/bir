//===- RISCVTest.cpp - RISCV architecture tests ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(RISCVTest, IntegerRegisters) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<RISCV>();
  Value zero = target->getX(0);
  ASSERT_TRUE(zero.getOwner<Constant>());
  EXPECT_EQ(zero.getOwner<Constant>().getValue(), b.getI64IntegerAttr(0));
  EXPECT_EQ(target->getX(31).getName(), "x31");
  Value sp = target->getX(2);
  EXPECT_EQ(sp, target->getX(2));
  auto sum = b.add(b.load(sp), zero);
  EXPECT_TRUE(succeeded(verify(sum)));
  EXPECT_TRUE(sum->hasTrait<OpTrait::IsCommutative>());
  EXPECT_FALSE(sum->hasAttr("flags"));
  EXPECT_EQ(sum.getRhs(), zero);
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), sp);
  auto less = b.zext(b.getI64Type(), b.slt(sum, zero));
  EXPECT_TRUE(succeeded(verify(less)));
  EXPECT_EQ(less.getType(), b.getI64Type());
  EXPECT_TRUE(less.getInput().getOwner<SLt>());
  auto below = b.zext(b.getI64Type(), b.ult(sum, zero));
  EXPECT_TRUE(below.getInput().getOwner<ULt>());
  auto write = b.store(sp, below);
  EXPECT_TRUE(succeeded(verify(write)));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.zext(b.getI64Type(), sum))));
  EXPECT_TRUE(failed(verify(b.store(sp, b.unknown(b.getI32Type())))));
}

TEST(RISCVTest, ResolvedJump) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  uint64_t address = 0xffffffff80000000ULL;
  auto jump = b.jump(address);
  ASSERT_TRUE(succeeded(verify(jump)));
  auto transfer =
      cast<ControlFlowInterface>(jump.getInstruction()).getControlFlow();
  EXPECT_EQ(transfer.getKind(), ControlFlow::Kind::Jump);
  EXPECT_EQ(transfer.getTarget(), address);
  auto link = ctx.getOrLoadArchitecture<RISCV>()->getX(1);
  auto ret = b.ret(b.load(link));
  EXPECT_EQ(ret.getControlFlow().getKind(), ControlFlow::Kind::Return);
  EXPECT_EQ(ret.getValue().getOwner<Load>().getSource(), link);
}
} // namespace
