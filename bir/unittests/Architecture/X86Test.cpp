//===- X86Test.cpp - X86 architecture tests -------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(X86Test, StackPointerAdjustment) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *x86 = ctx.getOrLoadArchitecture<X86>();
  Value esp = x86->esp;
  auto update = b.store(esp, esp + 4);
  EXPECT_TRUE(succeeded(verify(update)));
  EXPECT_EQ(esp.getType(), b.getI32Type());
  EXPECT_EQ(x86->rsp.getType(), b.getI64Type());
  std::string text;
  llvm::raw_string_ostream os(text);
  os << update;
  EXPECT_EQ(text, "esp = esp + 4");
}

TEST(X86Test, NativeInterfaces) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Instruction *cpuid = x86::CPUID::create(b);
  EXPECT_EQ(cpuid->getName().getStringRef(), "x86.cpuid");
  auto effects = dyn_cast<MemoryEffectOpInterface>(cpuid);
  ASSERT_TRUE(effects);
  EXPECT_TRUE(effects.hasNoEffect());
  auto ret = x86::Ret::create(b);
  EXPECT_EQ(cast<ControlFlowInterface>(ret.getInstruction())
                .getControlFlow()
                .getKind(),
            ControlFlow::Kind::Return);
}

TEST(X86Test, DeferCompareUntilUse) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>();
  Value lhs = b.load(target->eax);
  Value rhs = b.constant(b.getI32Type(), 4);
  Location site = ByteRangeLoc::get(&ctx, 0x40, 3);
  auto cmp = x86::Cmp::create(b, site, lhs, rhs);
  ASSERT_TRUE(succeeded(verify(cmp)));
  EXPECT_EQ(cmp->getNumResults(), 0u);
  auto flags = cmp->getAttrOfType<FlagWriteAttrInterface>("flags");
  ASSERT_TRUE(flags);
  Attribute expected[] = {x86::CFAttr::get(&ctx), x86::PFAttr::get(&ctx),
                          x86::AFAttr::get(&ctx), x86::ZFAttr::get(&ctx),
                          x86::SFAttr::get(&ctx), x86::OFAttr::get(&ctx)};
  EXPECT_EQ(flags.getWrittenFlags(), ArrayRef<Attribute>(expected));
  EXPECT_TRUE(lhs.hasOneUse());
  EXPECT_TRUE(rhs.hasOneUse());

  auto less = flags.materializeCondition(b, cmp, x86::LessAttr::get(&ctx));
  ASSERT_TRUE(succeeded(less));
  auto slt = less->getOwner<SLt>();
  ASSERT_TRUE(slt);
  EXPECT_EQ(slt.getLhs(), lhs);
  EXPECT_EQ(slt.getRhs(), rhs);
  EXPECT_EQ(slt.getLoc(), site);
  EXPECT_EQ(slt.getType(), b.getI1Type());

  auto below = flags.materializeCondition(b, cmp, x86::BelowAttr::get(&ctx));
  ASSERT_TRUE(succeeded(below));
  EXPECT_TRUE(below->getOwner<ULt>());
  auto sub = x86::Sub::create(b, lhs, rhs);
  EXPECT_EQ(sub.getFlags(), cmp.getFlags());
  auto equal = flags.materializeCondition(b, sub, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(equal));
  EXPECT_TRUE(equal->getOwner<Eq>());
  EXPECT_TRUE(sub->use_empty());
}

TEST(X86Test, AdditionFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value lhs = b.constant(b.getI8Type(), 255);
  Value rhs = b.constant(b.getI8Type(), 1);
  auto add = x86::Add::create(b, lhs, rhs);
  ASSERT_TRUE(succeeded(verify(add)));
  auto flags = cast<FlagWriteAttrInterface>(add->getAttr("flags"));
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, add, x86::LessAttr::get(&ctx))));
  EXPECT_TRUE(add->use_empty());
  auto carry = flags.materializeCondition(b, add, x86::BelowAttr::get(&ctx));
  ASSERT_TRUE(succeeded(carry));
  auto ult = carry->getOwner<ULt>();
  ASSERT_TRUE(ult);
  EXPECT_EQ(ult.getLhs(), add.getResult());
  EXPECT_EQ(ult.getRhs(), lhs);

  auto zero = flags.materializeCondition(b, add, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(zero));
  auto eq = zero->getOwner<Eq>();
  ASSERT_TRUE(eq);
  EXPECT_EQ(eq.getLhs(), add.getResult());
  EXPECT_EQ(eq.getRhs().getOwner<Constant>().getValue(), b.getI8IntegerAttr(0));
  EXPECT_TRUE(succeeded(verify(eq)));

  auto plain = b.add(lhs, rhs);
  plain->setAttr("flags", add.getFlags());
  EXPECT_TRUE(succeeded(
      flags.materializeCondition(b, plain, x86::EqualAttr::get(&ctx))));
}

TEST(X86Test, RejectUnrelatedFlags) {
  BIRContext ctx, other;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto cmp = x86::Cmp::create(b, x, x);
  auto flags = cmp.getFlags();
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, cmp, x86::EqualAttr::get(&other))));
  EXPECT_TRUE(failed(
      flags.materializeCondition(b, b.add(x, 1), x86::EqualAttr::get(&ctx))));
  SmallVector<Diagnostic> errors;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { errors.push_back(std::move(diag)); });
  cmp->setAttr("flags", x86::AddFlagsAttr::get(&ctx));
  EXPECT_TRUE(failed(verify(cmp)));
  Value bit = b.unknown(b.getI1Type());
  EXPECT_TRUE(failed(verify(x86::Cmp::create(b, bit, bit))));
  EXPECT_EQ(errors.size(), 2u);
}

TEST(X86Test, RegisterViews) {
  BIRContext ctx, other;
  auto *target = ctx.getOrLoadArchitecture<X86>();
  auto *high = target->getRegisterInfo(target->ah);
  ASSERT_NE(high, nullptr);
  EXPECT_EQ(high->fullWidthRegister, target->rax);
  EXPECT_EQ(high->bitOffset, 8u);
  EXPECT_FALSE(high->zeroExtendOnWrite);
  auto *sp = target->getRegisterInfo(target->esp);
  ASSERT_NE(sp, nullptr);
  EXPECT_EQ(sp->fullWidthRegister, target->rsp);
  EXPECT_TRUE(sp->zeroExtendOnWrite);
  EXPECT_FALSE(target->getRegisterInfo(target->r15w)->zeroExtendOnWrite);
  EXPECT_EQ(target->getRegisterInfo(target->r15d)->fullWidthRegister,
            target->r15);
  EXPECT_EQ(target->getRegisterInfo(other.getOrLoadArchitecture<X86>()->esp),
            nullptr);
}
} // namespace
