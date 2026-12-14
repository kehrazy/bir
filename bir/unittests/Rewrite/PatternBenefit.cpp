//===- PatternBenefit.cpp - RewritePattern benefit unit tests -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
#include "bir/IR/PatternMatch.h"
#include "bir/IR/Verifier.h"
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
struct ConstantOnRight : OpTraitRewritePattern<OpTrait::IsCommutative> {
  using Base::Base;

  LogicalResult matchAndRewrite(Instruction *op,
                                PatternRewriter &rewriter) const override {
    if (op->getNumOperands() != 2)
      return failure();
    Value lhs = op->getOperand(0), rhs = op->getOperand(1);
    if (!lhs.getOwner<Constant>() || rhs.getOwner<Constant>())
      return failure();
    rewriter.modifyOpInPlace(op, [&] { op->setOperands({rhs, lhs}); });
    return success();
  }
};

LogicalResult foldAddZero(Add op, PatternRewriter &rewriter) {
  auto rhs = op.getRhs().getOwner<Constant>();
  if (!rhs || !isa<IntegerAttr>(rhs.getValue()) ||
      !cast<IntegerAttr>(rhs.getValue()).getValue().isZero())
    return failure();
  rewriter.replaceOp(op, op.getLhs());
  return success();
}

TEST(PatternBenefitTest, InterleaveTraitAndConcreteRoots) {
  BIRContext ctx;
  RewritePatternSet patterns(&ctx);
  patterns.add(foldAddZero, /*benefit=*/2).add<ConstantOnRight>(&ctx);
  FrozenRewritePatternSet frozen(std::move(patterns));
  PatternApplicator applicator(frozen);
  applicator.applyCostModel([](const Pattern &pattern) {
    return PatternBenefit(pattern.getRootTraitID() ? 3 : 1);
  });

  PatternRewriter b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto sum = b.add(0, x);
  auto root = b.mul(sum, sum);
  unsigned failures = 0;
  ASSERT_TRUE(succeeded(applicator.matchAndRewrite(
      sum, b, {}, [&](const Pattern &) { ++failures; })));
  EXPECT_EQ(failures, 0u);
  EXPECT_EQ(sum.getLhs(), x);
  EXPECT_TRUE(sum.getResult().hasNUses(2));

  applicator.applyDefaultCostModel();
  ASSERT_TRUE(succeeded(applicator.matchAndRewrite(sum, b)));
  EXPECT_EQ(root.getLhs(), x);
  EXPECT_EQ(root.getRhs(), x);
  EXPECT_TRUE(x.hasNUses(2));
  EXPECT_TRUE(succeeded(verify(root)));

  auto sub = b.sub(0, x);
  EXPECT_TRUE(failed(applicator.matchAndRewrite(sub, b)));
  EXPECT_EQ(sub.getRhs(), x);
}
} // namespace
