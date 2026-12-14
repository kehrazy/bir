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

TEST(X86Test, CPUID) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value leaf = b.constant(b.getI32Type(), 1);
  Value subleaf = b.constant(b.getI32Type(), 0);
  auto cpuid = x86::CPUID::create(b, leaf, subleaf);
  ASSERT_TRUE(succeeded(verify(cpuid)));
  EXPECT_EQ(cpuid.getLeaf(), leaf);
  EXPECT_EQ(cpuid.getSubleaf(), subleaf);
  auto effects = dyn_cast<MemoryEffectOpInterface>(cpuid.getInstruction());
  ASSERT_TRUE(effects);
  EXPECT_TRUE(effects.hasNoEffect());
  EXPECT_EQ(ctx.getLoadedArchitecture<X86>(), nullptr);
  auto *x86 = ctx.getOrLoadArchitecture<X86>();
  auto write = b.store(x86->ecx, cpuid.getEcx());
  EXPECT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getSource().getOwner(), cpuid.getInstruction());
  EXPECT_EQ(write.getSource(), cpuid.getResult(2));
  EXPECT_TRUE(cpuid.getEax().use_empty());
  EXPECT_TRUE(cpuid.getEbx().use_empty());
  EXPECT_TRUE(cpuid.getEdx().use_empty());
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(
      verify(x86::CPUID::create(b, b.unknown(b.getI64Type()), subleaf))));
}

TEST(X86Test, WriteFlagsOnArithmeticOnly) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *x86 = ctx.getOrLoadArchitecture<X86>();
  auto sum = b.add(x86->esp, 4, x86->allFlags);
  auto write = b.store(x86->esp, sum);
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getSource().getOwner<Add>().getFlagsAttr(), x86->allFlags);
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), x86->esp);
  EXPECT_FALSE(write->hasAttr("flags"));
  EXPECT_EQ(b.sub(x86->esp, 4, x86->allFlags).getFlagsAttr(),
            sum.getFlagsAttr());

  std::string text;
  llvm::raw_string_ostream os(text);
  write->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(text.find("{flags = #x86.all_flags}"), std::string::npos);
}

TEST(X86Test, DeferCompareUntilUse) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>();
  Value lhs = b.load(target->eax);
  Value rhs = b.constant(b.getI32Type(), 4);
  Location site = ByteRangeLoc::get(&ctx, 0x40, 3);
  auto cmp = Sub::create(b, site, lhs, rhs, target->allFlags);
  ASSERT_TRUE(succeeded(verify(cmp)));
  EXPECT_TRUE(cmp->use_empty());
  auto flags = cmp.getFlagsAttr();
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
  auto sub = b.sub(lhs, rhs, target->allFlags);
  EXPECT_EQ(sub.getFlagsAttr(), cmp.getFlagsAttr());
  auto equal = flags.materializeCondition(b, sub, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(equal));
  EXPECT_TRUE(equal->getOwner<Eq>());
  auto write = b.store(target->eax, sub);
  EXPECT_EQ(write.getSource().getOwner(), sub.getInstruction());
  EXPECT_TRUE(cmp->use_empty());
}

TEST(X86Test, AdditionFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value lhs = b.constant(b.getI8Type(), 255);
  Value rhs = b.constant(b.getI8Type(), 1);
  auto *target = ctx.getOrLoadArchitecture<X86>();
  auto add = b.add(lhs, rhs, target->allFlags);
  ASSERT_TRUE(succeeded(verify(add)));
  auto flags = add.getFlagsAttr();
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
  EXPECT_FALSE(plain.getFlags());
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, plain, x86::EqualAttr::get(&ctx))));
}

TEST(X86Test, RejectUnrelatedFlags) {
  BIRContext ctx, other;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto cmp = b.sub(x, x, x86::AllFlagsAttr::get(&ctx));
  auto flags = cmp.getFlagsAttr();
  EXPECT_FALSE(flags.supportsProducer(nullptr));
  EXPECT_FALSE(flags.supportsProducer(b.load(x)));
  EXPECT_TRUE(flags.supportsProducer(cmp));
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, cmp, x86::EqualAttr::get(&other))));
  EXPECT_TRUE(failed(
      flags.materializeCondition(b, b.add(x, 1), x86::EqualAttr::get(&ctx))));
  SmallVector<Diagnostic> errors;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { errors.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(verify(b.mul(x, x, flags))));
  Value bit = b.unknown(b.getI1Type());
  EXPECT_TRUE(failed(verify(b.sub(bit, bit, flags))));
  cmp.removeFlagsAttr();
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, cmp, x86::EqualAttr::get(&ctx))));
  EXPECT_EQ(errors.size(), 2u);
}

TEST(X86Test, NamedInputs) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>();
  EXPECT_FALSE(target->esp.getOwner());
  EXPECT_EQ(target->ah.getType(), b.getI8Type());
  EXPECT_EQ(target->r15w.getType(), b.getI16Type());
  EXPECT_EQ(target->r15d.getType(), b.getI32Type());
  EXPECT_EQ(target->r15.getType(), b.getI64Type());
}
} // namespace
