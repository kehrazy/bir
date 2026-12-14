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
class SubFlagsAttr
    : public Attribute::AttrBase<SubFlagsAttr, Attribute, AttributeStorage,
                                 FlagWriteAttrInterface::Trait> {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(SubFlagsAttr)
  using Base::Base;

  void print(AsmPrinter &printer) const { printer << "#native.sub_flags"; }

  ArrayRef<Attribute> getWrittenFlags() const {
    return getContext()->getOrLoadArchitecture<Target>()->flags;
  }

  FailureOr<Value> materializeCondition(OpBuilder &builder,
                                        Instruction *producer,
                                        Attribute condition) const {
    return getContext()->getOrLoadArchitecture<Target>()->materializeCondition(
        builder, producer, condition);
  }
};

TEST(FlagWriteAttrInterfaceTest, DeferUntilConditionIsUsed) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto *target = ctx.getOrLoadArchitecture<Target>();
  Value lhs = builder.constant(builder.getI32Type(), 2);
  Value rhs = builder.constant(builder.getI32Type(), 1);
  auto sub = Sub::create(builder, ByteRangeLoc::get(&ctx, 8, 2), lhs, rhs);
  sub->setAttr("native.flags", SubFlagsAttr::get(&ctx));
  std::string text;
  llvm::raw_string_ostream os(text);
  sub->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(text.find("{native.flags = #native.sub_flags}"), std::string::npos);

  auto flags = dyn_cast<FlagWriteAttrInterface>(sub->getAttr("native.flags"));
  ASSERT_TRUE(flags);
  EXPECT_EQ(flags.getWrittenFlags(), ArrayRef<Attribute>(target->flags));
  EXPECT_TRUE(failed(flags.materializeCondition(
      builder, sub, builder.getStringAttr("unknown"))));
  EXPECT_TRUE(lhs.hasOneUse());
  EXPECT_TRUE(rhs.hasOneUse());
  EXPECT_TRUE(sub->use_empty());
  EXPECT_EQ(sub->getNumResults(), 1u);

  FailureOr<Value> result =
      flags.materializeCondition(builder, sub, target->signedLess);
  ASSERT_TRUE(succeeded(result));
  auto less = result->getOwner<LessThan>();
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

TEST(FlagWriteAttrInterfaceTest, RejectUnrelatedProducer) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto *target = ctx.getOrLoadArchitecture<Target>();
  Attribute flags = SubFlagsAttr::get(&ctx);
  auto input = builder.constant(builder.getI8Type(), 2);
  auto add = builder.add(input, 1);
  EXPECT_FALSE(isa<FlagWriteAttrInterface>(Attribute(target->signedLess)));
  EXPECT_FALSE(add->hasAttr("native.flags"));
  auto writes = cast<FlagWriteAttrInterface>(flags);
  EXPECT_TRUE(
      failed(writes.materializeCondition(builder, add, target->signedLess)));
}
} // namespace
