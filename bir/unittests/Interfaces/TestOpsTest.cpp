//===- TestOpsTest.cpp - Generated instruction tests ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TestOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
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
