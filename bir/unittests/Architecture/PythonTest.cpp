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
  EXPECT_TRUE(isa<python::ObjectType>(x.getType()));
  auto lhs = b.load(x);
  auto rhs = b.load(y);
  auto sum = python::BinaryAdd::create(b, lhs, rhs);
  EXPECT_EQ(sum.getType(), python::ObjectType::get(&ctx));
  EXPECT_FALSE(sum->hasTrait<OpTrait::IsCommutative>());
  EXPECT_FALSE(sum->hasAttr("flags"));
  EXPECT_FALSE(isa<MemoryEffectOpInterface>(sum.getInstruction()));
  auto assign = b.store(x, sum);
  ASSERT_TRUE(succeeded(verify(assign)));
  EXPECT_EQ(assign.getSource(), sum.getResult());
  auto load = cast<MemoryEffectOpInterface>(lhs.getInstruction());
  auto store = cast<MemoryEffectOpInterface>(assign.getInstruction());
  EXPECT_TRUE(load.getEffectOnValue<MemoryEffects::Read>(x));
  EXPECT_TRUE(store.getEffectOnValue<MemoryEffects::Write>(x));
  EXPECT_FALSE(store.getEffectOnValue<MemoryEffects::Write>(y));
  auto ret = b.ret(sum);
  EXPECT_EQ(ret.getControlFlow().getKind(), ControlFlow::Kind::Return);
  EXPECT_EQ(ret.getValue(), sum.getResult());
}

TEST(PythonTest, RejectIntegerArithmeticOnObjects) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value local = ctx.getOrLoadArchitecture<Python>()->createLocal("x");
  Value object = b.load(local);
  Value integer = b.constant(b.getI32Type(), 1);
  SmallVector<std::string> errors;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { errors.push_back(diag.str()); });
  EXPECT_TRUE(failed(verify(b.add(object, object))));
  EXPECT_TRUE(failed(verify(python::BinaryAdd::create(b, object, integer))));
  EXPECT_TRUE(failed(verify(b.store(local, integer))));
  ASSERT_EQ(errors.size(), 3u);
  EXPECT_NE(errors.front().find("!python.object"), std::string::npos);
}
} // namespace
