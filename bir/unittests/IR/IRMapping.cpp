//===- IRMapping.cpp - IR mapping tests -----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/IRMapping.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

TEST(IRMapping, TypedValue) {
  BIRContext context;
  OpBuilder builder(&context);
  Value i64Val = builder.constant(builder.getI64Type(), 0);
  Value i32Val = builder.constant(builder.getI32Type(), 0);

  IRMapping mapping;
  mapping.map(i64Val, i32Val);
  auto typedI64Val = cast<TypedValue<IntegerType>>(i64Val);
  EXPECT_EQ(mapping.lookup(typedI64Val), i32Val);
  mapping.erase(typedI64Val);
  EXPECT_EQ(mapping.lookupOrDefault(i64Val), i64Val);
}

TEST(IRMapping, InstructionClone) {
  BIRContext ctx;
  InstructionState state(UnknownLoc::get(&ctx), "no_results");
  Instruction *op = Instruction::create(state);

  IRMapping mapping;
  Instruction *copy = op->clone(mapping);
  EXPECT_EQ(mapping.lookupOrNull(op), copy);
  EXPECT_NE(op, copy);
  mapping.clear();
  EXPECT_FALSE(mapping.contains(op));
}

TEST(IRMapping, RemapSharedExpression) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto first = b.constant(b.getI32Type(), 2);
  first->setLoc(ByteRangeLoc::get(&ctx, 64, 4));
  first->setAttr("test.tag", b.getStringAttr("first"));
  auto second = first.clone();
  EXPECT_EQ(second.getLoc(), first.getLoc());
  EXPECT_EQ(second->getAttrDictionary(), first->getAttrDictionary());
  EXPECT_EQ(second.getValue(), first.getValue());
  second.setValue(b.getI32IntegerAttr(3));
  EXPECT_EQ(first.getValue(), b.getI32IntegerAttr(2));

  auto sum = b.add(first, 4);
  auto square = b.mul(sum, sum);
  IRMapping mapping;
  mapping.map(first.getResult(), second.getResult());
  auto copy = cast<Add>(b.clone(*sum.getInstruction(), mapping));
  EXPECT_EQ(mapping.lookup(sum.getResult()), copy.getResult());
  EXPECT_EQ(copy.getRhs(), sum.getRhs());
  EXPECT_EQ(copy.getLhs(), second.getResult());
  square.getRhsMutable().set(copy);
  EXPECT_EQ(square.getLhs(), sum.getResult());
  EXPECT_TRUE(sum.getResult().hasOneUse());
  EXPECT_TRUE(copy.getResult().hasOneUse());
  EXPECT_TRUE(succeeded(verify(square)));
}

TEST(IRMapping, RemapOutOfLineResults) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  InstructionState state(b.getUnknownLoc(), "many_results");
  state.types.assign(12, b.getI32Type());
  auto *original = b.create(state);
  IRMapping mapping;
  auto *copy = original->clone(mapping);
  for (auto [oldResult, newResult] :
       llvm::zip_equal(original->getResults(), copy->getResults())) {
    EXPECT_EQ(mapping.lookup(oldResult), newResult);
    EXPECT_EQ(newResult.getOwner(), copy);
    EXPECT_EQ(oldResult.getType(), newResult.getType());
  }
}
