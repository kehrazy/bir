//===- BuiltinOpsTest.cpp - Tests for built-in expressions ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
static_assert(sizeof(Add) == sizeof(Instruction *));
static_assert(Add::hasTrait<OpTrait::IsCommutative>());
static_assert(!Sub::hasTrait<OpTrait::IsCommutative>());

TEST(BuiltinOpsTest, BuildExpression) {
  BIRContext context;
  OpBuilder b(&context);
  auto type = b.getIntegerType(32);
  auto lhs = Unknown::create(b, type);
  auto rhs = Unknown::create(b, type);
  auto product = Mul::create(b, lhs, rhs);
  auto difference = Sub::create(b, lhs, rhs);
  auto sum = Add::create(b, product, difference);
  Instruction *root = sum;
  EXPECT_TRUE(succeeded(verify(root)));
  EXPECT_TRUE(isa<Add>(root));
  EXPECT_TRUE(root->hasTrait<OpTrait::IsCommutative>());
  EXPECT_EQ(root->getName().getStringRef(), "add");
  EXPECT_EQ(sum.getLhs().getOwner(), product.getInstruction());
  EXPECT_EQ(sum.getRhs().getOwner(), difference.getInstruction());
  EXPECT_EQ(sum.getResult().getType(), type);
  EXPECT_EQ(sum.getLhs().getOwner<Mul>().getInstruction(),
            product.getInstruction());
  EXPECT_FALSE(sum.getLhs().getOwner<Sub>());
  EXPECT_EQ(sum.getLhsMutable().getOwner(), root);
  EXPECT_EQ(sum.getLhsMutable().getOperandNumber(), 0u);
  EXPECT_TRUE(product.getResult().hasOneUse());
  sum.getLhsMutable().set(difference);
  EXPECT_TRUE(product.getResult().use_empty());
  EXPECT_EQ(llvm::range_size(difference.getResult().getUses()), 2u);
}

TEST(BuiltinOpsTest, AssignmentOwnsTheSumOperand) {
  BIRContext context;
  OpBuilder builder(&context);
  auto type = builder.getIntegerType(32);
  auto destination = Place::create(builder, type, "a");
  auto a = Read::create(builder, destination);
  auto b = Read::create(builder, Place::create(builder, type, "b"));
  auto sum = Add::create(builder, a, b);
  auto assign = Assign::create(builder, destination, sum);
  ASSERT_TRUE(succeeded(verify(assign)));
  EXPECT_EQ(assign->getNumResults(), 0u);
  EXPECT_EQ(assign.getSource().getOwner(), sum.getInstruction());
  ASSERT_TRUE(sum.getResult().hasOneUse());
  EXPECT_EQ(sum.getResult().use_begin()->getOwner(), assign.getInstruction());
  EXPECT_EQ(*a.getResult().user_begin(), sum.getInstruction());
  EXPECT_EQ(*b.getResult().user_begin(), sum.getInstruction());
  EXPECT_NE(assign.getDestination(), sum.getLhs());
  EXPECT_EQ(assign.getDestination(), a.getPlace());
  EXPECT_EQ(destination.getName().getValue(), "a");
  EXPECT_TRUE(failed(verify(Assign::create(builder, a, sum))));
  EXPECT_TRUE(failed(verify(Assign::create(
      builder, Place::create(builder, builder.getIntegerType(64), "a"), sum))));
}

TEST(BuiltinOpsTest, StackPointerAdjustment) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto esp = Place::create(b, b.getI32Type(), "esp");
  auto read = Read::create(b, esp);
  auto four = Constant::create(b, b.getI32Type(), 4);
  auto sum = Add::create(b, read, four);
  auto write = Assign::create(b, esp, sum);
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getDestination(), read.getPlace());
  EXPECT_NE(read.getResult(), Read::create(b, esp).getResult());
  EXPECT_TRUE(four->hasTrait<OpTrait::ConstantLike>());
  EXPECT_EQ(four.getValue(), b.getI32IntegerAttr(4));
  EXPECT_EQ(Constant::create(b, b.getI32IntegerAttr(4)).getValue(),
            four.getValue());
  four.setValue(b.getI64IntegerAttr(4));
  EXPECT_TRUE(failed(verify(write)));
}

TEST(BuiltinOpsTest, EraseSharedExpression) {
  BIRContext context;
  OpBuilder b(&context);
  auto leaf = Unknown::create(b, b.getIntegerType(32));
  auto shared = Sub::create(b, leaf, leaf);
  auto first = Mul::create(b, shared, shared);
  auto second = Add::create(b, shared, leaf);
  first->erase();
  EXPECT_TRUE(shared.getResult().hasOneUse());
  EXPECT_EQ(*shared.getResult().user_begin(), second.getInstruction());
  second->erase();
  EXPECT_TRUE(shared->use_empty());
  shared->erase();
  EXPECT_TRUE(leaf->use_empty());
}

TEST(BuiltinOpsTest, VerifyNestedExpressions) {
  BIRContext context;
  OpBuilder b(&context);
  auto a = Unknown::create(b, b.getIntegerType(32));
  auto b64 = Unknown::create(b, b.getIntegerType(64));
  auto child = Add::create(b, a, b64);
  auto root = Mul::create(b, child, child);
  EXPECT_TRUE(succeeded(verify(root, /*verifyRecursively=*/false)));
  EXPECT_TRUE(failed(verify(root)));
  child.getRhsMutable().set(a);
  EXPECT_TRUE(succeeded(verify(root)));
  child.getRhsMutable().set(root);
  EXPECT_TRUE(failed(verify(root)));
  child.getRhsMutable().drop();
  EXPECT_TRUE(failed(verify(root)));
}

TEST(BuiltinOpsTest, VerifyDeepSharedExpressions) {
  BIRContext context;
  OpBuilder b(&context);
  Instruction *root = Unknown::create(b, b.getIntegerType(32));
  for (int i = 0; i != 10000; ++i)
    root = Add::create(b, root, root);
  EXPECT_TRUE(succeeded(verify(root)));
}

TEST(BuiltinOpsTest, CheckOperandAndResultTypes) {
  BIRContext context;
  OpBuilder b(&context);
  auto b32 = b.getIntegerType(32);
  auto b64 = b.getIntegerType(64);
  Instruction *lhs = Unknown::create(b, b32);
  Instruction *rhs = Unknown::create(b, b64);
  EXPECT_TRUE(failed(verify(Add::create(b, lhs, rhs))));
  EXPECT_TRUE(failed(verify(Add::create(b, b64, lhs, lhs))));
  EXPECT_TRUE(succeeded(verify(Add::create(b, b32, lhs, lhs))));
}
} // namespace
