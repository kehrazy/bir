//===- SCFOpsTest.cpp - Structured control flow tests ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(SCFOpsTest, ExecuteRegion) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value dest = b.unknown(b.getI32Type());
  auto root =
      scf::ExecuteRegion::create(b, [&](OpBuilder &nested, Location loc) {
        Value next = nested.sub(nested.load(dest), 1);
        nested.store(dest, next);
        auto bit = nested.eq(next, nested.constant(dest.getType(), 0));
        scf::If::create(nested, loc, bit,
                        [](OpBuilder &body, Location) { body.jump(42); });
      });
  ASSERT_TRUE(succeeded(verify(root)));
  auto transfer = root.getControlFlow();
  EXPECT_EQ(transfer.getKind(), ControlFlow::Kind::ConditionalJump);
  EXPECT_EQ(transfer.getTarget(), 42u);
  auto copy = cast<scf::ExecuteRegion>(root->clone());
  EXPECT_TRUE(succeeded(verify(copy)));
  EXPECT_EQ(copy.getControlFlow().getTarget(), transfer.getTarget());
  EXPECT_NE(&copy.getRegion().front(), &root.getRegion().front());
}

TEST(SCFOpsTest, CloneForwardReferences) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto region = scf::ExecuteRegion::create(b, [&](OpBuilder &body, Location) {
    auto product = body.mul(x, x);
    auto sum = body.add(x, x);
    product->setOperands({sum, sum});
    scf::Yield::create(body, product.getResult());
  });
  ASSERT_TRUE(succeeded(verify(region)));
  auto clone = cast<scf::ExecuteRegion>(region->clone());
  ASSERT_TRUE(succeeded(verify(clone)));
  auto product = cast<Mul>(clone.getRegion().front().front());
  auto sum = product.getLhs().getOwner<Add>();
  ASSERT_TRUE(sum);
  EXPECT_EQ(sum->getParentOp(), clone.getInstruction());
  EXPECT_EQ(product.getRhs(), sum.getResult());
  EXPECT_EQ(sum.getLhs(), x);
}

TEST(SCFOpsTest, ConditionalStore) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value condition = b.unknown(b.getI1Type());
  Value dest = b.unknown(b.getI32Type());
  auto branch = scf::If::create(b, condition, [&](OpBuilder &nested, Location) {
    nested.store(dest, nested.load(dest));
  });
  ASSERT_TRUE(succeeded(verify(branch)));
  EXPECT_FALSE(b.getInsertionBlock());
  EXPECT_FALSE(branch.elseBlock());
  EXPECT_TRUE(isa<Load>(branch.thenBlock()->front()));
  EXPECT_TRUE(isa<scf::Yield>(branch.thenBlock()->back()));
  auto effects = getEffectsRecursively(branch);
  ASSERT_TRUE(effects);
  EXPECT_EQ(effects->size(), 2u);
  std::string text;
  llvm::raw_string_ostream os(text);
  os << branch;
  EXPECT_NE(text.find("if ("), std::string::npos);
  EXPECT_EQ(text.find("yield"), std::string::npos);
  text.clear();
  branch->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(text.find("\"scf.yield\""), std::string::npos);
  EXPECT_NE(text.find("\"store\""), std::string::npos);
}

TEST(SCFOpsTest, ConditionalTransfer) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value condition = b.unknown(b.getI1Type());
  auto jump = [](OpBuilder &nested, Location) { nested.jump(42); };
  auto branch = scf::If::create(b, condition, jump);
  EXPECT_EQ(branch.getControlFlow().getKind(),
            ControlFlow::Kind::ConditionalJump);
  EXPECT_EQ(branch.getControlFlow().getTarget(), 42u);
  auto split = scf::If::create(b, condition, jump, jump);
  EXPECT_EQ(split.getControlFlow().getKind(), ControlFlow::Kind::Structured);
}

TEST(SCFOpsTest, YieldTypes) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value condition = b.unknown(b.getI1Type());
  auto yield = [&](OpBuilder &nested, Location loc) {
    Value a = nested.constant(b.getI32Type(), 1);
    scf::Yield::create(nested, loc, ValueRange{a, condition});
  };
  auto branch = scf::If::create(b, condition, yield, yield);
  ASSERT_TRUE(succeeded(verify(branch)));
  ASSERT_EQ(branch.getNumResults(), 2u);
  EXPECT_EQ(branch.getResult(0).getType(), b.getI32Type());
  EXPECT_EQ(branch.getResult(1).getType(), b.getI1Type());
  Instruction *copy = branch->clone();
  EXPECT_TRUE(succeeded(verify(copy)));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  branch.elseBlock()->back().setOperand(0, condition);
  EXPECT_TRUE(failed(verify(branch)));
  EXPECT_TRUE(succeeded(verify(copy)));
  EXPECT_TRUE(failed(verify(scf::If::create(b, condition, yield))));
}

TEST(SCFOpsTest, InvalidBody) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  auto empty = [](OpBuilder &, Location) {};
  EXPECT_TRUE(
      failed(verify(scf::If::create(b, b.unknown(b.getI8Type()), empty))));
  EXPECT_TRUE(failed(verify(scf::Yield::create(b, ValueRange{}))));
  auto branch = scf::If::create(b, b.unknown(b.getI1Type()), empty);
  EXPECT_TRUE(succeeded(verify(branch)));
  branch.thenBlock()->back().erase();
  EXPECT_TRUE(failed(verify(branch)));
  branch.getThenRegion().emplaceBlock();
  EXPECT_TRUE(failed(verify(branch)));
}
} // namespace
