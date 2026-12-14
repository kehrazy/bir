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
} // namespace
