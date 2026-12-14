//===- ExpressionTest.cpp - Tests for expression trees --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Expression.h"
#include "bir/IR/Builders.h"
#include "gtest/gtest.h"
#include <string>

using namespace bir;

namespace {
struct Sum {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Sum)
  Operand lhs, rhs;
};

static_assert(sizeof(Operand) == 4);
static_assert(sizeof(Sum) == 8);

TEST(ExpressionTest, ResolveChildrenAfterGrowth) {
  BIRContext context;
  Builder builder(&context);
  Expr lhs = builder.create<int>(2);
  Expr rhs = builder.create<int>(3);
  const Expr expr = builder.create<Sum>(lhs, rhs);
  const auto *sum = dyn_cast<Sum>(expr);
  ASSERT_NE(sum, nullptr);
  for (int i = 0; i != 1024; ++i)
    builder.create<int>(i);
  EXPECT_EQ(expr.resolve(sum->lhs), lhs);
  EXPECT_EQ(*cast<int>(expr.resolve(sum->rhs)), 3);
  EXPECT_EQ(dyn_cast<int>(expr), nullptr);
}

TEST(ExpressionTest, PreserveOccurrences) {
  BIRContext context;
  Builder builder(&context);
  auto first = builder.create<std::string>("text");
  auto second = builder.create<std::string>("text");
  EXPECT_NE(first, second);
  EXPECT_EQ(*cast<std::string>(first), "text");
  EXPECT_EQ(dyn_cast_if_present<Sum>(Expr()), nullptr);
}
} // namespace
