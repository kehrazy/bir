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
#include "bir/IR/Verifier.h"
#include "llvm/ADT/BitVector.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
struct Split : Op<Split, OpTrait::ZeroOperands, OpTrait::VariadicResults> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Split)
  using Op::Op;
  static StringRef getOperationName() { return "split"; }
};

struct Join : Op<Join, OpTrait::VariadicOperands, OpTrait::OneResult,
                 OpTrait::OneTypedResult<IntegerType>::Impl> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Join)
  using Op::Op;
  static StringRef getOperationName() { return "join"; }
  LogicalResult verify() { return success(getNumOperands() != 1); }
};

static_assert(sizeof(TypedValue<IntegerType>) == sizeof(OpResult));
static_assert(sizeof(OpResult) == sizeof(void *));
static_assert(sizeof(Split) == sizeof(Instruction *));

TEST(InstructionTest, CloneBlockSuccessors) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  InstructionState state(InstructionName::get<Split>(&ctx));
  Region *region = state.addRegion();
  Block &entry = region->emplaceBlock();
  Block &exit = region->emplaceBlock();
  InstructionState branch(InstructionName::get<Split>(&ctx));
  branch.addSuccessors({&entry, &exit, &exit});
  entry.push_back(Instruction::create(branch));
  auto *op = builder.create(state);
  EXPECT_EQ(entry.back().getSuccessor(1), &exit);
  EXPECT_EQ(llvm::range_size(exit.getPredecessors()), 2u);
  EXPECT_EQ(exit.pred_begin().getSuccessorIndex(), 2u);
  auto *copy = op->clone();
  Region &cloned = copy->getRegion(0);
  EXPECT_EQ(cloned.front().getSuccessors()[0], &cloned.front());
  EXPECT_EQ(cloned.front().getSuccessors()[2], &cloned.back());
  EXPECT_EQ(*cloned.back().pred_begin(), &cloned.front());
  entry.back().setSuccessor(&entry, 2);
  EXPECT_TRUE(exit.hasOneUse());
  EXPECT_EQ(exit.pred_begin().getSuccessorIndex(), 1u);
  EXPECT_EQ(llvm::range_size(cloned.back().getPredecessors()), 2u);
  copy->erase();
  op->erase();
}

TEST(InstructionTest, NestedInsertion) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Region outer, inner;
  Block *body = b.createBlock(&outer);
  InstructionState state(InstructionName::get<Split>(&ctx));
  Instruction *last = b.create(state);
  b.setInsertionPoint(last);
  {
    OpBuilder::InsertionGuard guard(b);
    Block *nested = b.createBlock(&inner);
    EXPECT_EQ(b.clone(*last)->getBlock(), nested);
  }
  EXPECT_EQ(b.getInsertionBlock(), body);
  Instruction *first = b.create(state);
  EXPECT_EQ(&body->front(), first);
  EXPECT_EQ(&body->back(), last);
  first->remove();
  EXPECT_FALSE(first->getBlock());
  EXPECT_EQ(&body->front(), last);
}

TEST(InstructionTest, VerifyNestedBodies) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  InstructionState state(InstructionName::get<Split>(&ctx), {},
                         {b.getI16Type()});
  state.addRegion();
  auto *owner = b.create(state);
  auto &body = owner->getRegion(0);
  body.emplaceBlock();
  b.setInsertionPointToEnd(&body.emplaceBlock());
  auto *inner = b.create(InstructionState(InstructionName::get<Split>(&ctx), {},
                                          {b.getI16Type()}));
  auto *use = b.create(InstructionState(InstructionName::get<Join>(&ctx),
                                        {inner, inner}, {b.getI16Type()}));
  EXPECT_TRUE(succeeded(verify(owner)));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  use->setOperand(0, owner->getResult(0));
  EXPECT_TRUE(failed(verify(owner)));
  use->setOperand(0, inner->getResult(0));
  EXPECT_TRUE(succeeded(verify(owner)));
  use->remove();
  EXPECT_TRUE(failed(verify(owner)));
  use->erase();
  EXPECT_TRUE(succeeded(verify(owner)));
}

TEST(InstructionTest, RegionOwnership) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getI32Type();
  auto *input =
      b.create(InstructionState(InstructionName::get<Split>(&ctx), {}, {type}));
  InstructionState state(InstructionName::get<Split>(&ctx));
  Block &body = state.addRegion()->emplaceBlock();
  state.addRegion();
  auto *first = b.create(InstructionState(InstructionName::get<Join>(&ctx),
                                          {input, input}, {type}));
  auto *second = b.create(InstructionState(InstructionName::get<Join>(&ctx),
                                           {first, input}, {type}));
  body.push_back(first);
  body.push_back(second);
  Instruction *owner = b.create(state);
  EXPECT_EQ(owner->getNumRegions(), 2u);
  EXPECT_TRUE(owner->getRegion(1).empty());
  EXPECT_EQ(&owner->getRegion(0).front(), &body);
  EXPECT_EQ(first->getParentOp(), owner);
  EXPECT_EQ(second->getBlock(), &body);
  EXPECT_EQ(second->getParentRegion(), &owner->getRegion(0));

  auto *copy = owner->clone();
  Block &cloned = copy->getRegion(0).front();
  EXPECT_NE(&body, &cloned);
  EXPECT_EQ(cloned.back().getParentOp(), copy);
  EXPECT_EQ(cloned.back().getOperand(0).getOwner(), &cloned.front());
  EXPECT_EQ(cloned.back().getOperand(1).getOwner(), input);
  owner->erase();
  EXPECT_FALSE(input->use_empty());
  copy->erase();
  EXPECT_TRUE(input->use_empty());
}

TEST(InstructionTest, VerifyTraitsAndCustomInvariants) {
  BIRContext context;
  OpBuilder builder(&context);
  Type type = builder.getIntegerType(32);
  Instruction *source = builder.create(
      InstructionState(InstructionName::get<Split>(&context), {}, {type}));
  Instruction *missingResult = builder.create(
      InstructionState(InstructionName::get<Join>(&context), {}, {}));
  EXPECT_TRUE(failed(verify(missingResult)));
  Instruction *join = builder.create(
      InstructionState(InstructionName::get<Join>(&context), {source}, {type}));
  EXPECT_TRUE(failed(verify(join)));
  join->insertOperands(1, source->getResult(0));
  EXPECT_TRUE(succeeded(verify(join)));
  auto typed = cast<Join>(join);
  EXPECT_EQ(typed.getType().getWidth(), 32u);
  Value result = typed;
  EXPECT_EQ(result.getOwner(), join);
  EXPECT_EQ(typed.getOperand(0), source->getResult(0));
}

TEST(InstructionTest, ShareRegistrationWithinContext) {
  BIRContext first, second;
  InstructionName name = InstructionName::get<Split>(&first);
  EXPECT_EQ(name.getStringRef(), "split");
  EXPECT_TRUE(name.isRegistered());
  EXPECT_EQ(name, InstructionName("split", &first));
  InstructionName unknown("test.unregistered", &first);
  EXPECT_FALSE(unknown.isRegistered());
  EXPECT_EQ(unknown, InstructionName("test.unregistered", &first));
  EXPECT_NE(unknown, InstructionName("test.unregistered", &second));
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
    auto bits = cast<TypedValue<IntegerType>>(result);
    EXPECT_EQ(bits.getType().getWidth(), index + 1);
    EXPECT_EQ(bits, result);
    ++index;
  }
  EXPECT_EQ(index, 13u);

  ValueRange slots = inst->getResults();
  for (unsigned i = 0; i != slots.size(); ++i) {
    auto suffix = slots.drop_front(i);
    EXPECT_EQ(suffix.front(), inst->getResult(i));
    EXPECT_EQ(suffix.back(), inst->getResult(12));
  }
  EXPECT_TRUE(slots.drop_front(slots.size()).empty());
  InstructionState parent(InstructionName::get<Join>(&context));
  parent.addOperands(slots.slice(5, 5));
  parent.addTypes(IntegerType::get(&context, 32));
  Instruction *join = Instruction::create(parent);
  ValueRange operands = join->getOperands();
  EXPECT_TRUE(llvm::equal(operands, slots.slice(5, 5)));
  EXPECT_EQ(join->getOperands().drop_front(3).getBeginOperandIndex(), 3u);
  EXPECT_TRUE(
      llvm::equal(join->getOperandTypes(), slots.slice(5, 5).getTypes()));
  EXPECT_FALSE(inst->use_empty());
  EXPECT_TRUE(join->use_empty());
}

TEST(InstructionTest, PreserveResultSelection) {
  BIRContext context;
  OpBuilder builder(&context);
  Type low = IntegerType::get(&context, 8);
  Type high = IntegerType::get(&context, 24);
  Instruction *split = builder.create(
      InstructionState(InstructionName::get<Split>(&context), {}, {low, high}));
  OpResult first = split->getResult(0);
  OpResult second = split->getResult(1);
  Instruction *join = builder.create(
      InstructionState(InstructionName::get<Join>(&context), {second, first},
                       {IntegerType::get(&context, 32)}));
  for (int i = 0; i != 1024; ++i)
    builder.create(InstructionState(InstructionName::get<Split>(&context), {},
                                    {low, high}));
  ASSERT_TRUE(isa<Join>(join));
  EXPECT_FALSE(dyn_cast<Split>(join));
  EXPECT_EQ(join->getOperand(0).getOwner(), split);
  EXPECT_EQ(join->getOperand(0), second);
  EXPECT_EQ(join->getOperand(0).getType(), high);
  EXPECT_EQ(join->getOperand(1), first);
  EXPECT_EQ(join->getOperand(1).getType(), low);
  EXPECT_EQ(cast<Join>(*join).getContext(), &context);
}

TEST(InstructionTest, RelinkRepeatedOperands) {
  BIRContext context;
  OpBuilder builder(&context);
  Type type = IntegerType::get(&context, 32);
  Instruction *split = builder.create(InstructionState(
      InstructionName::get<Split>(&context), {}, {type, type}));
  OpResult first = split->getResult(0);
  OpResult second = split->getResult(1);
  Instruction *join = builder.create(InstructionState(
      InstructionName::get<Join>(&context), {first, first}, {type}));
  EXPECT_FALSE(first.hasOneUse());
  EXPECT_TRUE(second.use_empty());

  join->setOperand(0, second);
  ASSERT_TRUE(first.hasOneUse());
  EXPECT_EQ(first.use_begin()->getOperandNumber(), 1u);
  EXPECT_EQ(*second.user_begin(), join);
  second.replaceAllUsesWith(first);
  EXPECT_TRUE(second.use_empty());
  EXPECT_EQ(llvm::range_size(first.getUses()), 2u);

  auto newer = builder.create(InstructionState(
      InstructionName::get<Split>(&context), {}, {type, type}));
  join->setOperand(1, newer->getResult(1));
  EXPECT_TRUE(first.hasOneUse());
  EXPECT_TRUE(newer->getResult(1).hasOneUse());
}

TEST(InstructionTest, GrowAndShrinkOperands) {
  BIRContext context;
  OpBuilder builder(&context);
  Type type = IntegerType::get(&context, 32);
  auto split = builder.create(InstructionState(
      InstructionName::get<Split>(&context), {}, {type, type}));
  OpResult a = split->getResult(0);
  OpResult b = split->getResult(1);
  auto join = builder.create(
      InstructionState(InstructionName::get<Join>(&context), {a, b}, {type}));
  auto *inlineStorage = join->getOpOperands().data();
  OpResult result = join->getResult(0);

  join->eraseOperand(0);
  EXPECT_TRUE(a.use_empty());
  EXPECT_EQ(b.use_begin()->getOperandNumber(), 0u);
  join->insertOperands(0, a);
  EXPECT_EQ(inlineStorage, join->getOpOperands().data());

  join->insertOperands(1, {b, a});
  EXPECT_NE(inlineStorage, join->getOpOperands().data());
  EXPECT_EQ(join->getOperand(2), a);
  EXPECT_EQ(join->getOperand(3), b);
  join->setOperands(1, 2, b);
  EXPECT_TRUE(a.hasOneUse());
  EXPECT_EQ(llvm::range_size(b.getUses()), 2u);

  SmallVector<Value> extra(128, a);
  join->insertOperands(2, extra);
  ASSERT_EQ(join->getNumOperands(), 131u);
  EXPECT_EQ(result, join->getResult(0));
  EXPECT_EQ(llvm::range_size(a.getUses()), 129u);
  for (OpOperand &use : a.getUses()) {
    EXPECT_EQ(use.getOwner(), join);
    EXPECT_EQ(&join->getOpOperand(use.getOperandNumber()), &use);
  }
  llvm::BitVector eraseIndices(131, true);
  eraseIndices.reset(2);
  eraseIndices.reset(130);
  join->eraseOperands(eraseIndices);
  ASSERT_EQ(join->getNumOperands(), 2u);
  EXPECT_TRUE(a.hasOneUse());
  EXPECT_TRUE(b.hasOneUse());
  EXPECT_EQ(a.use_begin()->getOperandNumber(), 0u);
  EXPECT_EQ(b.use_begin()->getOperandNumber(), 1u);
  join->setOperands({});
  EXPECT_TRUE(a.use_empty());
  EXPECT_TRUE(b.use_empty());
}

TEST(InstructionTest, InitiallyEmptyOperands) {
  BIRContext context;
  OpBuilder builder(&context);
  Type type = IntegerType::get(&context, 32);
  auto split = builder.create(InstructionState(
      InstructionName::get<Split>(&context), {}, {type, type}));
  EXPECT_EQ(split->getOpOperands().data(), nullptr);
  auto join = builder.create(
      InstructionState(InstructionName::get<Join>(&context), {}, {type}));
  join->insertOperands(0, split->getResult(1));
  EXPECT_EQ(join->getOperand(0), split->getResult(1));
  join->dropAllReferences();
  EXPECT_TRUE(split->getResult(1).use_empty());
}
} // namespace
