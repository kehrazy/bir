//===- PatternMatchTest.cpp - Pattern matching and rewriting --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/PatternMatch.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
struct AnOpRewritePattern : OpRewritePattern<Add> {
  AnOpRewritePattern(BIRContext *context)
      : OpRewritePattern(context, /*benefit=*/1,
                         /*generatedNames=*/{Sub::getOperationName()}) {}

  LogicalResult matchAndRewrite(Add op,
                                PatternRewriter &rewriter) const override {
    return failure();
  }
};
TEST(OpRewritePatternTest, GetGeneratedNames) {
  BIRContext context;
  AnOpRewritePattern pattern(&context);
  EXPECT_EQ(pattern.getRootKind(), InstructionName::get<Add>(&context));
  ArrayRef<InstructionName> ops = pattern.getGeneratedOps();

  ASSERT_EQ(ops.size(), 1u);
  ASSERT_EQ(ops.front().getStringRef(), Sub::getOperationName());
}
} // end anonymous namespace

namespace {
template <int ID>
struct ConstructorArgumentPattern : RewritePattern {
  ConstructorArgumentPattern(BIRContext *context, std::string argument,
                             std::vector<std::string> *arguments)
      : RewritePattern(MatchAnyOpTypeTag(), /*benefit=*/1, context) {
    arguments->push_back(std::move(argument));
  }

  LogicalResult matchAndRewrite(Instruction *,
                                PatternRewriter &) const override {
    return failure();
  }
};

using ConstructorArgumentPattern0 = ConstructorArgumentPattern<0>;
using ConstructorArgumentPattern1 = ConstructorArgumentPattern<1>;

TEST(RewritePatternSetTest, CopyArgumentsWhenAddingMultiplePatterns) {
  BIRContext context;
  std::vector<std::string> arguments;

  RewritePatternSet addPatterns(&context);
  addPatterns.add<ConstructorArgumentPattern0, ConstructorArgumentPattern1>(
      &context, std::string("add"), &arguments);
  EXPECT_EQ(arguments, (std::vector<std::string>{"add", "add"}));

  arguments.clear();
  RewritePatternSet labeledPatterns(&context);
  labeledPatterns
      .addWithLabel<ConstructorArgumentPattern0, ConstructorArgumentPattern1>(
          {"test"}, &context, std::string("addWithLabel"), &arguments);
  EXPECT_EQ(arguments,
            (std::vector<std::string>{"addWithLabel", "addWithLabel"}));

  arguments.clear();
  RewritePatternSet insertPatterns(&context);
  insertPatterns
      .insert<ConstructorArgumentPattern0, ConstructorArgumentPattern1>(
          &context, std::string("insert"), &arguments);
  EXPECT_EQ(arguments, (std::vector<std::string>{"insert", "insert"}));
}
} // end anonymous namespace

namespace {
LogicalResult anOpRewritePatternFunc(Add op, PatternRewriter &rewriter) {
  return failure();
}
TEST(AnOpRewritePatternTest, PatternFuncAttributes) {
  BIRContext context;
  RewritePatternSet patterns(&context);

  patterns.add(anOpRewritePatternFunc, /*benefit=*/3,
               /*generatedNames=*/{Sub::getOperationName()});
  ASSERT_EQ(patterns.getNativePatterns().size(), 1U);
  auto &pattern = patterns.getNativePatterns().front();
  ASSERT_EQ(pattern->getBenefit(), 3);
  ASSERT_EQ(pattern->getGeneratedOps().size(), 1U);
  ASSERT_EQ(pattern->getGeneratedOps().front().getStringRef(),
            Sub::getOperationName());
}
} // end anonymous namespace

namespace {
struct TestListener : RewriterBase::Listener {
  SmallVector<Instruction *> modified;
  Instruction *replaced = nullptr;
  Instruction *erased = nullptr;

  void notifyOperationModified(Instruction *op) override {
    modified.push_back(op);
  }
  void notifyOperationReplaced(Instruction *op, ValueRange) override {
    EXPECT_FALSE(op->use_empty());
    replaced = op;
  }
  void notifyOperationErased(Instruction *op) override {
    EXPECT_TRUE(op->use_empty());
    erased = op;
  }
};

TEST(IRRewriterTest, RewriteOneOccurrence) {
  BIRContext ctx;
  TestListener listener;
  IRRewriter rewriter(&ctx, &listener);
  Value x = rewriter.constant(rewriter.getI32Type(), 2);
  auto sum = rewriter.add(x, 1);
  auto product = rewriter.mul(sum, sum);
  bool all = true;
  EXPECT_TRUE(rewriter.replaceUsesWithIf(
      sum.getResult(), x,
      [&](OpOperand &use) { return &use == &product.getRhsMutable(); }, &all));
  EXPECT_FALSE(all);
  EXPECT_EQ(product.getLhs(), sum.getResult());
  EXPECT_EQ(product.getRhs(), x);
  EXPECT_EQ(listener.modified, (SmallVector<Instruction *>{product}));
  rewriter.replaceOp(sum, x);
  EXPECT_EQ(listener.replaced, sum.getInstruction());
  EXPECT_EQ(listener.erased, sum.getInstruction());
  EXPECT_EQ(product.getLhs(), x);
  EXPECT_EQ(listener.modified.size(), 2u);
  EXPECT_TRUE(x.hasNUses(2));
  EXPECT_TRUE(succeeded(verify(product)));
}

TEST(IRRewriterTest, ReplaceSharedExpression) {
  BIRContext ctx;
  IRRewriter rewriter(&ctx);
  Value x = rewriter.constant(rewriter.getI8Type(), 2);
  auto sum = rewriter.add(x, 4);
  Location site = ByteRangeLoc::get(&ctx, 64, 2);
  sum->setLoc(site);
  auto root = rewriter.mul(sum, sum);
  auto replacement =
      rewriter.replaceOpWithNewOp<Sub>(sum, sum.getLhs(), sum.getRhs());
  EXPECT_EQ(replacement.getLoc(), site);
  EXPECT_EQ(root.getLhs(), replacement.getResult());
  EXPECT_EQ(root.getRhs(), replacement.getResult());
  EXPECT_TRUE(replacement.getResult().hasNUses(2));
  EXPECT_TRUE(succeeded(verify(root)));
}
} // namespace
