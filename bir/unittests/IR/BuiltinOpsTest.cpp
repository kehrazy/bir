//===- BuiltinOpsTest.cpp - Tests for built-in expressions ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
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
  EXPECT_TRUE(succeeded(root->verifyInvariants()));
  EXPECT_TRUE(isa<Add>(root));
  EXPECT_TRUE(root->hasTrait<OpTrait::IsCommutative>());
  EXPECT_EQ(root->getName().getStringRef(), "add");
  EXPECT_EQ(sum.getLhs().getOwner(), product.getInstruction());
  EXPECT_EQ(sum.getRhs().getOwner(), difference.getInstruction());
  EXPECT_EQ(sum.getResult().getType(), type);
  EXPECT_EQ(sum.getLhsMutable().getOperandNumber(), 0u);
  EXPECT_TRUE(product.getResult().hasOneUse());
  sum.getLhsMutable().set(difference);
  EXPECT_TRUE(product.getResult().use_empty());
  EXPECT_EQ(llvm::range_size(difference.getResult().getUses()), 2u);
}

TEST(BuiltinOpsTest, EraseSharedExpression) {
  BIRContext context;
  OpBuilder b(&context);
  auto leaf = Unknown::create(b, b.getIntegerType(32));
  auto shared = Sub::create(b, leaf, leaf);
  auto first = Mul::create(b, shared, shared);
  auto second = Add::create(b, shared, leaf);
  first->erase();
  EXPECT_TRUE(first->isErased());
  EXPECT_TRUE(shared.getResult().hasOneUse());
  EXPECT_EQ(*shared.getResult().user_begin(), second.getInstruction());
  second->erase();
  EXPECT_TRUE(shared->use_empty());
  shared->erase();
  EXPECT_TRUE(leaf->use_empty());
}

TEST(BuiltinOpsTest, PublishOnlyValidInstructions) {
  struct Listener : OpBuilder::Listener {
    void notifyInstructionCreated(Instruction *inst) override {
      created.push_back(inst);
    }
    SmallVector<Instruction *> created;
  } listener;
  BIRContext context, other;
  OpBuilder b(&context, &listener);
  auto lhs = b.create<Unknown>(b.getIntegerType(32));
  auto rhs = b.create<Unknown>(b.getIntegerType(64));
  OpBuilder foreign(&other);
  auto external = Unknown::create(foreign, foreign.getIntegerType(32));
  ASSERT_EQ(listener.created.size(), 2u);
  EXPECT_TRUE(failed(b.createChecked<Add>(lhs, rhs)));
  EXPECT_TRUE(failed(b.createChecked<Add>(lhs, external)));
  EXPECT_TRUE(lhs->use_empty());
  EXPECT_TRUE(rhs->use_empty());
  EXPECT_TRUE(external->use_empty());
  EXPECT_EQ(listener.created.size(), 2u);
  auto sum = b.createChecked<Add>(lhs, lhs);
  ASSERT_TRUE(succeeded(sum));
  ASSERT_EQ(listener.created.size(), 3u);
  EXPECT_EQ(listener.created.back(), sum->getInstruction());
  EXPECT_EQ(llvm::range_size(lhs.getResult().getUses()), 2u);
}

TEST(BuiltinOpsTest, CheckOperandAndResultTypes) {
  BIRContext context;
  OpBuilder b(&context);
  auto b32 = b.getIntegerType(32);
  auto b64 = b.getIntegerType(64);
  Instruction *lhs = Unknown::create(b, b32);
  Instruction *rhs = Unknown::create(b, b64);
  EXPECT_TRUE(failed(Add::create(b, lhs, rhs)->verifyInvariants()));
  EXPECT_TRUE(failed(Add::create(b, b64, lhs, lhs)->verifyInvariants()));
  EXPECT_TRUE(succeeded(Add::create(b, b32, lhs, lhs)->verifyInvariants()));
}
} // namespace
