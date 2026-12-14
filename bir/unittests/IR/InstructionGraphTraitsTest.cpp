//===- InstructionGraphTraitsTest.cpp - Expression graph traversal --------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/InstructionGraphTraits.h"
#include "TestArchitecture.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "llvm/ADT/DepthFirstIterator.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(InstructionGraphTraitsTest, SharedExpression) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  Instruction *a = builder.load(target->a);
  Instruction *b = builder.load(target->b);
  Instruction *sum = Add::create(builder, a, b);
  Instruction *square = Mul::create(builder, sum, sum);
  Instruction *root = builder.store(target->a, square);
  EXPECT_EQ(llvm::to_vector(llvm::children<Instruction *>(square)),
            (SmallVector<Instruction *>{sum, sum}));
  EXPECT_EQ(llvm::to_vector(llvm::depth_first(root)),
            (SmallVector<Instruction *>{root, square, sum, a, b}));
  EXPECT_EQ(llvm::to_vector(llvm::inverse_depth_first(a)),
            (SmallVector<Instruction *>{a, sum, square, root}));
  const Instruction *constRoot = root;
  auto order = llvm::post_order(constRoot);
  EXPECT_EQ(llvm::to_vector(order),
            (SmallVector<const Instruction *>{a, b, sum, square, root}));
}

TEST(InstructionGraphTraitsTest, Cycles) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Location site = ByteRangeLoc::get(&ctx, 0, 1);
  auto input = Unknown::create(builder, builder.getI32Type());
  auto a = Add::create(builder, site, input, input);
  auto b = Mul::create(builder, ByteRangeLoc::get(&ctx, 1, 1), a, a);
  SmallVector<Diagnostic> reports;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &d) { reports.push_back(std::move(d)); });
  a.getRhsMutable().set(a);
  EXPECT_TRUE(failed(verify(b)));
  ASSERT_EQ(reports.size(), 1u);
  EXPECT_EQ(reports.front().getLocation(), site);
  EXPECT_TRUE(reports.front().getNotes().empty());
  a.getRhsMutable().set(b);
  EXPECT_TRUE(failed(verify(b)));
  ASSERT_EQ(reports.size(), 2u);
  EXPECT_TRUE(llvm::hasSingleElement(reports.back().getNotes()));
  a.getRhsMutable().set(input);
  EXPECT_TRUE(succeeded(verify(b)));
}
} // namespace
