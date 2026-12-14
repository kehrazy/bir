//===- ControlFlowInterfacesTest.cpp - Control flow tests -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "TestOps.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
using namespace bir::test;

struct RepeatModel : ControlFlowInterface::ExternalModel<RepeatModel, Repeat> {
  explicit RepeatModel(uint64_t start) : start(start) {}
  ControlFlow getControlFlow(Instruction *) const {
    return ControlFlow::getJump(start);
  }

  uint64_t start;
};

TEST(ControlFlowInterfaceTest, AttachToExistingInstruction) {
  BIRContext context;
  OpBuilder builder(&context);
  Instruction *inst = Repeat::create(builder);
  EXPECT_FALSE(dyn_cast<ControlFlowInterface>(inst));

  context.attachInterface<RepeatModel>(0x1000);
  auto original = dyn_cast<ControlFlowInterface>(inst);
  ASSERT_TRUE(original);
  EXPECT_EQ(original.getInstruction(), inst);
  EXPECT_EQ(original.getControlFlow().getKind(), ControlFlow::Kind::Jump);
  context.attachInterface<RepeatModel>(0x2000);
  EXPECT_EQ(original.getControlFlow().getTarget(), 0x1000u);
  EXPECT_EQ(cast<ControlFlowInterface>(inst).getControlFlow().getTarget(),
            0x2000u);
}

TEST(ControlFlowInterfaceTest, NativeTrait) {
  BIRContext context;
  OpBuilder builder(&context);
  Instruction *inst = Halt::create(builder);
  EXPECT_TRUE(inst->hasTrait<ControlFlowInterface::Trait>());
  ASSERT_TRUE(isa<ControlFlowInterface>(inst));
  EXPECT_EQ(cast<ControlFlowInterface>(inst).getControlFlow().getKind(),
            ControlFlow::Kind::Trap);
}
} // namespace
