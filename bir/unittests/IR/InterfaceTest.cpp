//===- InterfaceTest.cpp - Tests for object interfaces --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Interface.h"
#include "bir/IR/BIRContext.h"
#include "bir/IR/Builders.h"
#include "gtest/gtest.h"
#include <string>
#include <type_traits>

#include "TestInterfaces.h.inc"

using namespace bir;
using test::CostInterface;

namespace {
struct Divide {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Divide)

  unsigned getLatency() const { return 12; }
  unsigned getCost(unsigned count) const { return count * getLatency(); }
};

static_assert(std::is_trivially_copyable_v<CostInterface::Model<Divide>>);

TEST(InterfaceTest, AttachToExistingObject) {
  BIRContext first, second;
  Divide divide;
  Object object = first.bind(divide);
  EXPECT_FALSE(dyn_cast<CostInterface>(object));

  first.attachInterface<CostInterface::Model<Divide>>();
  auto cost = dyn_cast<CostInterface>(object);
  ASSERT_TRUE(cost);
  EXPECT_EQ(cost.getCost(3), 36u);
  EXPECT_EQ(cast<Divide>(cost), &divide);
  EXPECT_FALSE(isa<CostInterface>(second.bind(divide)));
}

TEST(InterfaceTest, QueryExpressionDirectly) {
  BIRContext context;
  const Expr expr = Builder(&context).create<Divide>();
  EXPECT_FALSE(isa<CostInterface>(expr));
  context.attachInterface<CostInterface::Model<Divide>>();
  EXPECT_EQ(dyn_cast<CostInterface>(expr).getCost(2), 24u);
  EXPECT_FALSE(dyn_cast_if_present<CostInterface>(Expr()));
}

struct CopyCost : CostInterface::ExternalModel<CopyCost, std::string> {
  explicit CopyCost(unsigned latency) : latency(latency) {}

  unsigned getLatency(const std::string &) const { return latency; }
  unsigned getCost(const std::string &text, unsigned count) const {
    return text.size() * count * latency;
  }

  unsigned latency;
};

TEST(InterfaceTest, ReplaceExternalModel) {
  BIRContext context;
  context.attachInterface<CopyCost>(2);
  std::string text = "abc";
  Object object = context.bind(text);
  auto original = cast<CostInterface>(object);

  context.attachInterface<CopyCost>(4);
  EXPECT_EQ(original.getCost(2), 12u);
  EXPECT_EQ(cast<CostInterface>(object).getCost(2), 24u);
  EXPECT_EQ(cast<CostInterface>(original).getLatency(), 4u);
}

TEST(InterfaceTest, DestroyReplacedModelsWithContext) {
  struct TrackedCost final : CopyCost {
    explicit TrackedCost(unsigned &count) : CopyCost(2), count(count) {}
    ~TrackedCost() { ++count; }
    unsigned &count;
  };

  unsigned count = 0;
  {
    BIRContext context;
    context.attachInterface<TrackedCost>(count);
    context.attachInterface<TrackedCost>(count);
    EXPECT_EQ(count, 0u);
  }
  EXPECT_EQ(count, 2u);
}

struct FixedCost : CostInterface::FallbackModel<FixedCost> {
  unsigned getLatency(Object) const { return 1; }
  unsigned getCost(Object, unsigned count) const { return count; }
};

TEST(InterfaceTest, ShareModelAcrossNativeTypes) {
  BIRContext context;
  context.attachInterface<FixedCost, Divide>();
  context.attachInterface<FixedCost, int>();
  Divide divide;
  int number = 0;
  EXPECT_EQ(cast<CostInterface>(context.bind(divide)).getLatency(), 1u);
  EXPECT_EQ(cast<CostInterface>(context.bind(number)).getCost(3), 3u);
  EXPECT_FALSE(dyn_cast_if_present<CostInterface>(Object()));
}
} // namespace
