//===- TypesTest.cpp - Tests for expression result types ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinTypes.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(TypesTest, UniqueIntegerWidthsPerContext) {
  BIRContext first, second;
  Type type = IntegerType::get(&first, 37);
  EXPECT_EQ(type.getContext(), &first);
  EXPECT_EQ(cast<IntegerType>(type).getWidth(), 37u);
  EXPECT_EQ(type, IntegerType::get(&first, 37));
  EXPECT_NE(type, IntegerType::get(&first, 38));
  EXPECT_NE(type, IntegerType::get(&second, 37));
}
} // namespace
