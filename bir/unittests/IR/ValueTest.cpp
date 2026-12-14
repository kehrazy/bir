//===- ValueTest.cpp - Value unit tests -----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Value.h"
#include "bir/IR/Builders.h"
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/InstructionSupport.h"
#include "gtest/gtest.h"

using namespace bir;

static Instruction *createOp(BIRContext *context, ArrayRef<Value> operands = {},
                             ArrayRef<Type> resultTypes = {}) {
  return Instruction::create(InstructionState(
      InstructionName("foo.bar", context), operands, resultTypes));
}

namespace {
TEST(ValueTest, NamedInput) {
  BIRContext ctx;
  Type type = Builder(&ctx).getI32Type();
  Value input = Value::createInput("a", type);
  EXPECT_EQ(input.getName(), "a");
  EXPECT_EQ(input.getType(), type);
  EXPECT_EQ(input.getOwner(), nullptr);
  EXPECT_NE(input, Value::createInput("a", type));
}

TEST(ValueTest, ResultUsers) {
  BIRContext ctx;
  SmallVector<Type> types(9, Builder(&ctx).getI32Type());
  auto *op = createOp(&ctx, {}, types);
  auto *first = createOp(&ctx, {op->getResult(1)});
  auto *last = createOp(&ctx, {op->getResult(7), op->getResult(7)});
  EXPECT_EQ(llvm::to_vector(op->getUsers()),
            (SmallVector<Instruction *>{first, last, last}));
  EXPECT_TRUE(first->getUses().empty());
  last->erase();
  EXPECT_TRUE(llvm::hasSingleElement(op->getUses()));
  first->erase();
  EXPECT_TRUE(op->getUsers().empty());
}

TEST(ValueTest, getNumUses) {
  BIRContext context;
  Builder builder(&context);

  Instruction *op0 =
      createOp(&context, /*operands=*/{}, builder.getIntegerType(16));

  Value v0 = op0->getResult(0);
  EXPECT_EQ(v0.getNumUses(), (unsigned)0);

  Instruction *op1 = createOp(&context, {v0}, builder.getIntegerType(16));
  EXPECT_EQ(v0.getNumUses(), (unsigned)1);

  Instruction *op2 = createOp(&context, {v0, v0}, builder.getIntegerType(16));
  EXPECT_EQ(v0.getNumUses(), (unsigned)3);

  op2->destroy();
  op1->destroy();
  op0->destroy();
}

TEST(ValueTest, hasNUses) {
  BIRContext context;
  Builder builder(&context);

  Instruction *op0 =
      createOp(&context, /*operands=*/{}, builder.getIntegerType(16));
  Value v0 = op0->getResult(0);
  EXPECT_TRUE(v0.hasNUses(0));
  EXPECT_FALSE(v0.hasNUses(1));

  Instruction *op1 = createOp(&context, {v0}, builder.getIntegerType(16));
  EXPECT_FALSE(v0.hasNUses(0));
  EXPECT_TRUE(v0.hasNUses(1));

  Instruction *op2 = createOp(&context, {v0, v0}, builder.getIntegerType(16));
  EXPECT_FALSE(v0.hasNUses(0));
  EXPECT_FALSE(v0.hasNUses(1));
  EXPECT_TRUE(v0.hasNUses(3));

  op2->destroy();
  op1->destroy();
  op0->destroy();
}

TEST(ValueTest, hasNUsesOrMore) {
  BIRContext context;
  Builder builder(&context);

  Instruction *op0 =
      createOp(&context, /*operands=*/{}, builder.getIntegerType(16));
  Value v0 = op0->getResult(0);
  EXPECT_TRUE(v0.hasNUsesOrMore(0));
  EXPECT_FALSE(v0.hasNUsesOrMore(1));

  Instruction *op1 = createOp(&context, {v0}, builder.getIntegerType(16));
  EXPECT_TRUE(v0.hasNUsesOrMore(0));
  EXPECT_TRUE(v0.hasNUsesOrMore(1));
  EXPECT_FALSE(v0.hasNUsesOrMore(2));

  Instruction *op2 = createOp(&context, {v0, v0}, builder.getIntegerType(16));
  EXPECT_TRUE(v0.hasNUsesOrMore(0));
  EXPECT_TRUE(v0.hasNUsesOrMore(1));
  EXPECT_TRUE(v0.hasNUsesOrMore(3));
  EXPECT_FALSE(v0.hasNUsesOrMore(4));

  op2->destroy();
  op1->destroy();
  op0->destroy();
}
} // end anonymous namespace
