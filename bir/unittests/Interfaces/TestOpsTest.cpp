//===- TestOpsTest.cpp - Generated instruction tests ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TestOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(GeneratedOpTest, VariadicValues) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value head = b.unknown(b.getI32Type());
  Value byte = b.unknown(b.getI8Type());
  auto empty = test::Ranges::create(b, {}, head, {});
  ASSERT_TRUE(succeeded(verify(empty)));
  EXPECT_TRUE(empty.getTail().empty());
  EXPECT_TRUE(empty.getOutputs().empty());
  auto op = test::Ranges::create(b, {head.getType(), head.getType()}, head,
                                 {byte, byte});
  ASSERT_TRUE(succeeded(verify(op)));
  EXPECT_EQ(op.getHead(), head);
  EXPECT_EQ(op.getTail().size(), 2u);
  EXPECT_TRUE(byte.hasNUses(2));
  EXPECT_EQ(op.getOutputs()[1].getOwner(), op.getInstruction());
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  op->setOperand(2, head);
  EXPECT_TRUE(failed(verify(op)));
  op->setOperand(2, byte);
  op.getOutputs()[1].setType(byte.getType());
  EXPECT_TRUE(failed(verify(op)));
}

TEST(GeneratedOpTest, OptionalValues) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto empty = test::Maybe::create(b, Type{});
  ASSERT_TRUE(succeeded(verify(empty)));
  EXPECT_FALSE(empty.getInput());
  EXPECT_FALSE(empty.getOutput());
  Value byte = b.unknown(b.getI8Type());
  auto op = test::Maybe::create(b, b.getI32Type(), byte);
  ASSERT_TRUE(succeeded(verify(op)));
  EXPECT_EQ(op.getInput(), byte);
  EXPECT_EQ(op.getOutput().getType(), b.getI32Type());
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  op->insertOperands(1, byte);
  EXPECT_TRUE(failed(verify(op)));
}

TEST(GeneratedOpTest, Attributes) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto kind = b.getStringAttr("local");
  auto op = test::Annotated::create(b, kind);
  EXPECT_TRUE(succeeded(verify(op)));
  EXPECT_EQ(op.getKindAttr(), kind);
  EXPECT_EQ(op.getKind(), "local");
  EXPECT_FALSE(op.getIndex());
  auto index = b.getI8IntegerAttr(1);
  op.setIndexAttr(index);
  ASSERT_TRUE(op.getIndex());
  EXPECT_EQ(*op.getIndex(), index);
  EXPECT_EQ(op.removeIndexAttr(), index);
  EXPECT_FALSE(op.getIndexAttr());
  EXPECT_TRUE(succeeded(verify(op)));
  op.setKindAttr(b.getStringAttr("argument"));
  EXPECT_EQ(op.getKind(), "argument");
}

TEST(GeneratedOpTest, AttributeConstraints) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Location site = ByteRangeLoc::get(&ctx, 8, 1);
  auto op = test::Annotated::create(b, site, b.getStringAttr("local"),
                                    b.getI8IntegerAttr(2));
  SmallVector<Diagnostic> reports;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { reports.push_back(std::move(diag)); });
  EXPECT_TRUE(succeeded(verify(op)));
  auto invalid = b.getStringAttr("bad index");
  op->setAttr("index", invalid);
  EXPECT_TRUE(failed(verify(op)));
  op->removeAttr("kind");
  EXPECT_TRUE(failed(verify(op)));
  ASSERT_EQ(reports.size(), 2u);
  EXPECT_EQ(reports.front().getLocation(), site);
  EXPECT_EQ(reports.front().getArguments().back().getAsAttribute(), invalid);
  EXPECT_EQ(reports.back().str(),
            "'test.annotated' op requires attribute 'kind'");
}
} // namespace
