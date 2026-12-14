//===- ControlFlowInterfacesTest.cpp - Control flow tests -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "TestOps.h"
#include "bir/Rewrite/PatternApplicator.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
using namespace bir::test;

struct RepeatModel : ControlFlowInterface::ExternalModel<RepeatModel, Repeat> {
  explicit RepeatModel(uint64_t start) : start(start) {}
  ControlFlow getControlFlow(Instruction *) const {
    return ControlFlow::getJump(start);
  }

  uint64_t start;
};

TEST(ControlFlowInterfaceTest, AttachToExistingInstruction) {
  BIRContext context;
  OpBuilder builder(&context);
  Instruction *inst = Repeat::create(builder);
  EXPECT_FALSE(dyn_cast<ControlFlowInterface>(inst));

  context.attachInterface<RepeatModel>(0x1000);
  auto original = dyn_cast<ControlFlowInterface>(inst);
  ASSERT_TRUE(original);
  EXPECT_EQ(original.getInstruction(), inst);
  EXPECT_EQ(original.getControlFlow().getKind(), ControlFlow::Kind::Jump);
  context.attachInterface<RepeatModel>(0x2000);
  EXPECT_EQ(original.getControlFlow().getTarget(), 0x1000u);
  EXPECT_EQ(cast<ControlFlowInterface>(inst).getControlFlow().getTarget(),
            0x2000u);
}

TEST(ControlFlowInterfaceTest, NativeTrait) {
  BIRContext context;
  OpBuilder builder(&context);
  Instruction *inst = Halt::create(builder);
  EXPECT_TRUE(inst->hasTrait<ControlFlowInterface::Trait>());
  ASSERT_TRUE(isa<ControlFlowInterface>(inst));
  EXPECT_EQ(cast<ControlFlowInterface>(inst).getControlFlow().getKind(),
            ControlFlow::Kind::Trap);
}

struct AnnotateJump : OpInterfaceRewritePattern<ControlFlowInterface> {
  using Base::Base;

  LogicalResult matchAndRewrite(ControlFlowInterface op,
                                PatternRewriter &rewriter) const override {
    auto target = op.getControlFlow().getTarget();
    if (!target)
      return rewriter.notifyMatchFailure(op, "expected a direct jump");
    rewriter.modifyOpInPlace(op, [&] {
      op->setAttr("test.target", rewriter.getI64IntegerAttr(*target));
    });
    return success();
  }
};

TEST(ControlFlowInterfaceTest, MatchAfterFreezingPatterns) {
  BIRContext context;
  RewritePatternSet patterns(&context);
  patterns.add<AnnotateJump>(&context);
  FrozenRewritePatternSet frozen(std::move(patterns));
  PatternApplicator applicator(frozen);
  applicator.applyDefaultCostModel();

  struct Listener : RewriterBase::Listener {
    void
    notifyMatchFailure(Location loc,
                       llvm::function_ref<void(Diagnostic &)> reason) override {
      Diagnostic diag(loc, DiagnosticSeverity::Remark);
      reason(diag);
      message = diag.str();
    }
    void notifyPatternEnd(const Pattern &, LogicalResult result) override {
      applied.push_back(succeeded(result));
    }
    std::string message;
    SmallVector<bool> applied;
  } listener;
  PatternRewriter rewriter(&context);
  rewriter.setListener(&listener);

  auto repeat = Repeat::create(rewriter);
  EXPECT_TRUE(failed(applicator.matchAndRewrite(repeat, rewriter)));
  EXPECT_TRUE(listener.applied.empty());

  auto halt = Halt::create(rewriter);
  EXPECT_TRUE(failed(applicator.matchAndRewrite(halt, rewriter)));
  EXPECT_EQ(listener.message, "expected a direct jump");

  context.attachInterface<RepeatModel>(0x1000);
  ASSERT_TRUE(succeeded(applicator.matchAndRewrite(repeat, rewriter)));
  EXPECT_EQ(repeat->getAttrOfType<IntegerAttr>("test.target").getInt(), 0x1000);
  EXPECT_EQ(listener.applied, (SmallVector<bool>{false, true}));
}
} // namespace
