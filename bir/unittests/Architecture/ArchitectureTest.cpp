//===- ArchitectureTest.cpp - Mixed architecture analysis -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/Architecture/X86/X86.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(ArchitectureTest, SharedArithmetic) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *x86 = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto *rv = ctx.getOrLoadArchitecture<RISCV>();
  Value esp = x86->esp, sp = rv->getX(2);
  auto add = x86->decode({0x83, 0xc4, 4}, 0x1000);
  ASSERT_TRUE(succeeded(add));
  auto lifted = add->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto x86Update = cast<Store>(*lifted);
  EXPECT_EQ(x86Update.getDestination(), esp);
  auto rvUpdate = b.store(sp, b.add(b.load(sp), 4));
  auto x86Sum = x86Update.getSource().getOwner<Add>();
  auto rvSum = rvUpdate.getSource().getOwner<Add>();
  ASSERT_TRUE(x86Sum);
  ASSERT_TRUE(rvSum);
  EXPECT_EQ(x86Sum->getName(), rvSum->getName());
  EXPECT_EQ(x86Sum.getFlagsAttr(), add->getFlags());
  EXPECT_FALSE(rvSum.getFlags());
  for (auto store : {x86Update, rvUpdate}) {
    ASSERT_TRUE(succeeded(verify(store)));
    auto sum = store.getSource().getOwner<Add>();
    auto effects = cast<MemoryEffectOpInterface>(sum.getInstruction());
    EXPECT_TRUE(effects.hasNoEffect());
    auto read = cast<MemoryEffectOpInterface>(sum.getLhs().getOwner());
    EXPECT_TRUE(
        read.getEffectOnValue<MemoryEffects::Read>(store.getDestination()));
    auto write = cast<MemoryEffectOpInterface>(store.getInstruction());
    EXPECT_TRUE(
        write.getEffectOnValue<MemoryEffects::Write>(store.getDestination()));
  }
}

TEST(ArchitectureTest, MixedViews) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *native = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto *bytecode = ctx.getOrLoadArchitecture<Python>();
  auto *rv = ctx.getOrLoadArchitecture<RISCV>();
  auto image = ByteRangeLoc::get(&ctx, 0, 1, b.getStringAttr("image"));
  auto payload = ByteRangeLoc::get(&ctx, 0, 1, b.getStringAttr("payload"));
  EXPECT_NE(image, payload);
  auto local = bytecode->createLocal("esp");
  EXPECT_NE(local, native->esp);

  auto load = Load::create(b, payload, local);
  auto cpuid = x86::CPUID::create(b, image, Load::create(b, image, native->eax),
                                  Load::create(b, image, native->ecx));
  Instruction *roots[] = {cpuid,
                          Return::create(b, image),
                          load,
                          Return::create(b, payload, load),
                          b.add(rv->getX(2), rv->getX(0)),
                          b.jump(64)};

  SmallVector<ControlFlow::Kind> transfers;
  SmallVector<MemoryEffects::EffectInstance> effects;
  for (Instruction *root : roots) {
    ASSERT_TRUE(succeeded(verify(root)));
    if (auto flow = dyn_cast<ControlFlowInterface>(root))
      transfers.push_back(flow.getControlFlow().getKind());
    if (auto memory = dyn_cast<MemoryEffectOpInterface>(root))
      memory.getEffects(effects);
  }
  EXPECT_EQ(transfers, (SmallVector<ControlFlow::Kind>{
                           ControlFlow::Kind::Return, ControlFlow::Kind::Return,
                           ControlFlow::Kind::Jump}));
  ASSERT_EQ(effects.size(), 1u);
  EXPECT_EQ(effects.front().getValue(), local);
  EXPECT_EQ(ctx.getLoadedArchitecture<X86>(x86::Mode::Long64), native);
  EXPECT_EQ(ctx.getLoadedArchitecture<RISCV>(), rv);
  EXPECT_EQ(ctx.getLoadedArchitecture<Python>(), bytecode);
}
} // namespace
