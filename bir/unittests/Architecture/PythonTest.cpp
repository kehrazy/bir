//===- PythonTest.cpp - Python architecture tests -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(PythonTest, FastLocals) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<Python>();
  Value x = target->createLocal("x");
  Value y = target->createLocal("y");
  EXPECT_NE(x, target->createLocal("x"));
  EXPECT_TRUE(isa<python::LocalType>(x.getType()));
  auto lhs = python::LoadFast::create(b, x);
  auto rhs = python::LoadFast::create(b, y);
  auto sum = python::BinaryAdd::create(b, lhs, rhs);
  EXPECT_EQ(sum.getType(), python::ObjectType::get(&ctx));
  EXPECT_FALSE(sum->hasAttr("flags"));
  EXPECT_FALSE(isa<MemoryEffectOpInterface>(sum.getInstruction()));
  auto assign = python::StoreFast::create(b, x, sum);
  ASSERT_TRUE(succeeded(verify(assign)));
  EXPECT_EQ(assign.getValue(), sum.getResult());
  auto load = cast<MemoryEffectOpInterface>(lhs.getInstruction());
  auto store = cast<MemoryEffectOpInterface>(assign.getInstruction());
  EXPECT_TRUE(load.getEffectOnValue<MemoryEffects::Read>(x));
  EXPECT_TRUE(store.getEffectOnValue<MemoryEffects::Write>(x));
  EXPECT_FALSE(store.getEffectOnValue<MemoryEffects::Write>(y));
  auto ret = python::ReturnValue::create(b, sum);
  EXPECT_EQ(ret.getControlFlow().getKind(), ControlFlow::Kind::Return);
  EXPECT_EQ(ret.getValue(), sum.getResult());
}

TEST(PythonTest, RejectSlotAsObject) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value slot = ctx.getOrLoadArchitecture<Python>()->createLocal("x");
  auto ret = python::ReturnValue::create(b, slot);
  std::string error;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { error = diag.str(); });
  EXPECT_TRUE(failed(verify(ret)));
  EXPECT_NE(error.find("!python.local"), std::string::npos);
}
} // namespace
