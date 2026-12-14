//===- ObjectTest.cpp - Tests for native object views ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Object.h"
#include "bir/IR/BIRContext.h"
#include "gtest/gtest.h"
#include <string>
#include <utility>
#include <vector>

using namespace bir;

namespace {
TEST(ObjectTest, BorrowNativeValue) {
  BIRContext context;
  std::vector<std::string> names = {"entry"};
  const Object object = context.bind(names);
  EXPECT_EQ(dyn_cast<decltype(names)>(object), &names);
  EXPECT_FALSE(isa<std::vector<int>>(object));
  EXPECT_EQ(dyn_cast<std::string>(object), nullptr);
  EXPECT_EQ(object, context.bind(std::as_const(names)));
}

TEST(ObjectTest, DistinguishContexts) {
  BIRContext first, second;
  const int value = 42;
  EXPECT_NE(first.bind(value), second.bind(value));
  EXPECT_EQ(cast<int>(first.bind(value)), &value);
  EXPECT_EQ(cast<int>(second.bind(value)), &value);
}

TEST(ObjectTest, OwnNonTrivialValue) {
  BIRContext context;
  auto first = context.own<std::string>(128, 'a');
  auto second = context.own<std::string>(128, 'a');
  EXPECT_NE(first, second);
  EXPECT_EQ(*cast<std::string>(first), std::string(128, 'a'));
}

TEST(ObjectTest, NullView) {
  Object object;
  EXPECT_FALSE(object);
  EXPECT_EQ(dyn_cast_if_present<int>(object), nullptr);
}
} // namespace
