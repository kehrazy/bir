//===- PatternBenefit.cpp - RewritePattern benefit unit tests -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
#include "bir/IR/PatternMatch.h"
#include "bir/Rewrite/PatternApplicator.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(PatternBenefitTest, BenefitOrder) {
  // A higher-benefit match-any pattern can fail before the specific match.
  BIRContext context;

  OpBuilder builder(&context);
  auto root = Unknown::create(builder, builder.getI32Type());

  struct Pattern1 : public OpRewritePattern<Unknown> {
    Pattern1(bir::BIRContext *context, bool *called)
        : OpRewritePattern<Unknown>(context, /*benefit=*/1), called(called) {}

    llvm::LogicalResult
    matchAndRewrite(Unknown /*op*/,
                    bir::PatternRewriter & /*rewriter*/) const override {
      *called = true;
      return failure();
    }

  private:
    bool *called;
  };

  struct Pattern2 : public RewritePattern {
    Pattern2(BIRContext *context, bool *called)
        : RewritePattern(MatchAnyOpTypeTag(), /*benefit=*/2, context),
          called(called) {}

    llvm::LogicalResult
    matchAndRewrite(Instruction * /*op*/,
                    bir::PatternRewriter & /*rewriter*/) const override {
      *called = true;
      return failure();
    }

  private:
    bool *called;
  };

  RewritePatternSet patterns(&context);

  bool called1 = false;
  bool called2 = false;

  patterns.add<Pattern1>(&context, &called1);
  patterns.add<Pattern2>(&context, &called2);

  FrozenRewritePatternSet frozenPatterns(std::move(patterns));
  PatternApplicator pa(frozenPatterns);
  pa.applyDefaultCostModel();

  PatternRewriter rewriter(&context);
  (void)pa.matchAndRewrite(root, rewriter);

  EXPECT_TRUE(called1);
  EXPECT_TRUE(called2);
}

TEST(PatternBenefitTest, DynamicallyImpossiblePattern) {
  BIRContext context;

  OpBuilder builder(&context);
  auto root = Unknown::create(builder, builder.getI32Type());

  struct TestPattern : public OpRewritePattern<Unknown> {
    TestPattern(BIRContext *context, PatternBenefit benefit, bool *called)
        : OpRewritePattern<Unknown>(context, benefit), called(called) {}

    LogicalResult
    matchAndRewrite(Unknown /*op*/,
                    PatternRewriter & /*rewriter*/) const override {
      *called = true;
      return failure();
    }

  private:
    bool *called;
  };

  RewritePatternSet patterns(&context);

  bool called1 = false;
  bool called2 = false;

  patterns.add<TestPattern>(&context, PatternBenefit(1), &called1);
  patterns.add<TestPattern>(&context, PatternBenefit(2), &called2);

  FrozenRewritePatternSet frozenPatterns(std::move(patterns));
  PatternApplicator pa(frozenPatterns);

  // The cost model can dynamically disable a pattern. Such a pattern
  // must not be attempted, even when other patterns have the same root.
  pa.applyCostModel([](const Pattern &pattern) {
    if (pattern.getBenefit().getBenefit() == 2)
      return PatternBenefit::impossibleToMatch();
    return pattern.getBenefit();
  });

  PatternRewriter rewriter(&context);
  (void)pa.matchAndRewrite(root, rewriter);

  EXPECT_TRUE(called1);
  EXPECT_FALSE(called2);
}
} // namespace
