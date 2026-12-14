//===- ControlFlowInterfacesTest.cpp - Control flow tests -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "bir/IR/Builders.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
struct Repeat {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Repeat)
  uint64_t start;
};

struct RepeatModel : ControlFlowInterface::ExternalModel<RepeatModel, Repeat> {
  ControlFlow getControlFlow(const Repeat &repeat) const {
    return ControlFlow::getJump(repeat.start);
  }
};

TEST(ControlFlowInterfaceTest, ModelDecodedAndLiftedOperations) {
  BIRContext context;
  const Repeat instruction{0x1000};
  Object decoded = context.bind(instruction);
  Expr lifted = Builder(&context).create<Repeat>(instruction);
  EXPECT_FALSE(dyn_cast<ControlFlowInterface>(decoded));
  EXPECT_FALSE(dyn_cast<ControlFlowInterface>(lifted));

  context.attachInterface<RepeatModel>();
  auto flow = cast<ControlFlowInterface>(decoded).getControlFlow();
  EXPECT_EQ(flow.getKind(), ControlFlow::Kind::Jump);
  EXPECT_EQ(flow.getTarget(), 0x1000u);
  EXPECT_EQ(cast<ControlFlowInterface>(lifted).getControlFlow().getTarget(),
            flow.getTarget());
}
} // namespace
