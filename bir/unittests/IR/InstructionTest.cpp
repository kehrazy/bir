//===- InstructionTest.cpp - Tests for typed result slots -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Instruction.h"
#include "bir/IR/Builders.h"
#include "bir/IR/OpDefinition.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
struct Split : Op<Split> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Split)
  using Op::Op;
  static StringRef getOperationName() { return "split"; }
};

struct Join : Op<Join> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Join)
  using Op::Op;
  static StringRef getOperationName() { return "join"; }
};

static_assert(sizeof(OpResult) == sizeof(void *));
static_assert(sizeof(Split) == sizeof(Instruction *));

TEST(InstructionTest, ShareRegistrationWithinContext) {
  BIRContext first, second;
  InstructionName name = InstructionName::get<Split>(&first);
  EXPECT_EQ(name.getStringRef(), "split");
  EXPECT_EQ(name, InstructionName::get<Split>(&first));
  EXPECT_NE(name, InstructionName::get<Split>(&second));
  EXPECT_NE(name, InstructionName::get<Join>(&first));
}

TEST(InstructionTest, OutOfLineResults) {
  BIRContext context;
  InstructionState state(InstructionName::get<Split>(&context));
  for (unsigned width = 1; width != 14; ++width)
    state.types.push_back(IntegerType::get(&context, width));
  Instruction *inst = Instruction::create(state);
  unsigned index = 0;
  for (OpResult result : inst->getResults()) {
    EXPECT_EQ(result.getOwner(), inst);
    EXPECT_EQ(result.getResultNumber(), index);
    EXPECT_EQ(result.getType(), state.types[index]);
    ++index;
  }
  EXPECT_EQ(index, 13u);
}

TEST(InstructionTest, PreserveResultSelection) {
  BIRContext context;
  OpBuilder builder(&context);
  Type low = IntegerType::get(&context, 8);
  Type high = IntegerType::get(&context, 24);
  Split split = builder.create<Split>({low, high}, {});
  OpResult first = split->getResult(0);
  OpResult second = split->getResult(1);
  Instruction *join =
      builder.create<Join>({IntegerType::get(&context, 32)}, {second, first});
  for (int i = 0; i != 1024; ++i)
    builder.create<Split>({low, high}, {});
  ASSERT_TRUE(isa<Join>(join));
  EXPECT_FALSE(dyn_cast<Split>(join));
  EXPECT_EQ(join->getOperand(0), split.getInstruction());
  EXPECT_EQ(join->getOperandResult(0), second);
  EXPECT_EQ(join->getOperandResult(0).getType(), high);
  EXPECT_EQ(join->getOperandResult(1), first);
  EXPECT_EQ(join->getOperandResult(1).getType(), low);
  EXPECT_EQ(cast<Join>(*join).getContext(), &context);
}

TEST(InstructionTest, RelinkRepeatedOperands) {
  BIRContext context;
  OpBuilder builder(&context);
  Type type = IntegerType::get(&context, 32);
  Split split = builder.create<Split>({type, type}, {});
  OpResult first = split->getResult(0);
  OpResult second = split->getResult(1);
  Join join = builder.create<Join>({type}, {first, first});
  EXPECT_FALSE(first.hasOneUse());
  EXPECT_TRUE(second.use_empty());

  join->setOperand(0, second);
  ASSERT_TRUE(first.hasOneUse());
  EXPECT_EQ(first.use_begin()->getOperandNumber(), 1u);
  EXPECT_EQ(*second.user_begin(), join.getInstruction());
  second.replaceAllUsesWith(first);
  EXPECT_TRUE(second.use_empty());
  EXPECT_EQ(llvm::range_size(first.getUses()), 2u);

  auto newer = builder.create<Split>({type, type}, {});
  join->setOperand(1, newer->getResult(1));
  EXPECT_TRUE(first.hasOneUse());
  EXPECT_TRUE(newer->getResult(1).hasOneUse());
}
} // namespace
