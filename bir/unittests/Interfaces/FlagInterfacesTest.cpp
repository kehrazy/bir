//===- FlagInterfacesTest.cpp - Deferred flag conditions ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/FlagInterfaces.h"
#include "TestOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;
using namespace bir::test::native;

namespace {
TEST(FlagWriteAttrInterfaceTest, DeferUntilConditionIsUsed) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Value lhs = builder.constant(builder.getI32Type(), 2);
  Value rhs = builder.constant(builder.getI32Type(), 1);
  auto sub = Sub::create(builder, ByteRangeLoc::get(&ctx, 8, 2), lhs, rhs,
                         SubFlagsAttr::get(&ctx));
  std::string text;
  llvm::raw_string_ostream os(text);
  sub->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(text.find("{flags = #native.sub_flags}"), std::string::npos);

  auto flags = dyn_cast<FlagsInterface>(sub.getInstruction());
  ASSERT_TRUE(flags);
  Attribute expected[] = {NegativeAttr::get(&ctx), OverflowAttr::get(&ctx),
                          ZeroAttr::get(&ctx)};
  EXPECT_EQ(flags.getWrittenFlags(), ArrayRef<Attribute>(expected));
  EXPECT_EQ(flags.getWrittenFlags().data(),
            SubFlagsAttr::get(&ctx).getWrittenFlags().data());
  EXPECT_TRUE(failed(
      flags.materializeCondition(builder, builder.getStringAttr("unknown"))));
  EXPECT_TRUE(lhs.hasOneUse());
  EXPECT_TRUE(rhs.hasOneUse());
  EXPECT_TRUE(sub->use_empty());
  EXPECT_EQ(sub->getNumResults(), 1u);

  FailureOr<Value> result =
      flags.materializeCondition(builder, SignedLessAttr::get(&ctx));
  ASSERT_TRUE(succeeded(result));
  auto less = result->getOwner<SLt>();
  ASSERT_TRUE(less);
  EXPECT_TRUE(succeeded(verify(less)));
  EXPECT_EQ(less.getLoc(), sub.getLoc());
  EXPECT_EQ(less.getType(), builder.getI1Type());
  EXPECT_EQ(less.getLhs(), lhs);
  EXPECT_EQ(less.getRhs(), rhs);
  EXPECT_TRUE(lhs.hasNUses(2));
  EXPECT_TRUE(rhs.hasNUses(2));
  EXPECT_TRUE(sub->use_empty());
}

TEST(FlagWriteAttrInterfaceTest, SharedAndUnorderedWrites) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto flags = SubFlagsAttr::get(&ctx);
  auto zero = ZeroAttr::get(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto first = b.sub(x, 1, flags);
  auto second = b.sub(x, 2, flags);
  auto shared = b.mul(first, first);
  auto distinct = b.mul(first, second);
  auto producer = findReachingFlagWrite({shared}, zero);
  ASSERT_TRUE(producer);
  EXPECT_EQ(producer.getInstruction(), first.getInstruction());
  EXPECT_FALSE(findReachingFlagWrite({distinct}, zero));
  EXPECT_FALSE(findReachingFlagWrite({}, zero));
}

TEST(FlagWriteAttrInterfaceTest, RejectUnrelatedProducer) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto flags = SubFlagsAttr::get(&ctx);
  auto input = builder.constant(builder.getI8Type(), 2);
  auto add = builder.add(input, 1);
  EXPECT_FALSE(
      isa<FlagWriteAttrInterface>(Attribute(SignedLessAttr::get(&ctx))));
  auto effects = cast<FlagsInterface>(add.getInstruction());
  EXPECT_TRUE(effects.getReadFlags().empty());
  EXPECT_TRUE(effects.getWrittenFlags().empty());
  EXPECT_TRUE(effects.getUndefinedFlags().empty());
  EXPECT_FALSE(effects.isConditional());
  EXPECT_TRUE(
      failed(effects.materializeCondition(builder, SignedLessAttr::get(&ctx))));
  auto sub = builder.sub(input, 1, flags);
  EXPECT_EQ(sub.getFlagsAttr(), flags);
  EXPECT_EQ(sub.removeFlagsAttr(), flags);
  EXPECT_FALSE(sub.getFlags());
  sub->setAttr("flags", SignedLessAttr::get(&ctx));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(sub)));
  auto writes = cast<FlagWriteAttrInterface>(flags);
  EXPECT_TRUE(failed(
      writes.materializeCondition(builder, add, SignedLessAttr::get(&ctx))));
}
} // namespace
