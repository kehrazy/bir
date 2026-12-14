//===- ArchitectureTest.cpp - Architecture-provided values ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Architecture.h"
#include "TestArchitecture.h"
#include "bir/IR/Builders.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;
using bir::test::TestArchitecture;

namespace {
TEST(ArchitectureTest, ValueIdentity) {
  BIRContext ctx, other;
  EXPECT_EQ(ctx.getLoadedArchitecture<TestArchitecture>(), nullptr);
  auto *arch = ctx.getOrLoadArchitecture<TestArchitecture>();
  EXPECT_EQ(arch, ctx.getOrLoadArchitecture<TestArchitecture>());
  EXPECT_EQ(arch, ctx.getLoadedArchitecture<TestArchitecture>());
  Value esp = arch->esp;
  EXPECT_FALSE(isa<OpResult>(esp));
  EXPECT_FALSE(esp.getOwner());
  EXPECT_EQ(esp.getName(), "esp");
  EXPECT_EQ(esp, arch->esp);
  EXPECT_NE(other.getOrLoadArchitecture<TestArchitecture>()->esp, esp);
}

class StackMachine final : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(StackMachine)

  explicit StackMachine(BIRContext *ctx)
      : Architecture("test", ctx, TypeID::get<StackMachine>()) {
    ctx->getOrLoadArchitecture<TestArchitecture>();
  }
};

TEST(ArchitectureTest, IdentityIsIndependentOfSpelling) {
  BIRContext ctx;
  auto *stack = ctx.getOrLoadArchitecture<StackMachine>();
  auto *native = ctx.getLoadedArchitecture<TestArchitecture>();
  ASSERT_NE(native, nullptr);
  EXPECT_EQ(native->getName(), stack->getName());
  EXPECT_NE(native->getTypeID(), stack->getTypeID());
  EXPECT_EQ(ctx.getLoadedArchitecture<StackMachine>(), stack);
}

class ConfiguredTarget final : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(ConfiguredTarget)

  ConfiguredTarget(BIRContext *ctx, StringRef cpu, unsigned width)
      : Architecture(cpu, ctx, TypeID::get<ConfiguredTarget>()),
        input(addValue("input", IntegerType::get(ctx, width))) {}

  static void profile(llvm::FoldingSetNodeID &id, StringRef cpu,
                      unsigned width) {
    id.AddString(cpu);
    id.AddInteger(width);
  }

  Value input;
};

TEST(ArchitectureTest, ConstructorArguments) {
  BIRContext ctx;
  std::string cpu = "v1";
  auto *target = ctx.getOrLoadArchitecture<ConfiguredTarget>(cpu, 32);
  cpu = "v2";
  EXPECT_EQ(target, ctx.getLoadedArchitecture<ConfiguredTarget>("v1", 32));
  EXPECT_EQ(target, ctx.getOrLoadArchitecture<ConfiguredTarget>("v1", 32));
  EXPECT_EQ(ctx.getLoadedArchitecture<ConfiguredTarget>(cpu, 32), nullptr);
  EXPECT_NE(target, ctx.getOrLoadArchitecture<ConfiguredTarget>(cpu, 32));
  EXPECT_NE(target->input,
            ctx.getOrLoadArchitecture<ConfiguredTarget>("v1", 64)->input);
}

class RecursiveTarget : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(RecursiveTarget)
  explicit RecursiveTarget(BIRContext *ctx)
      : Architecture("recursive", ctx, TypeID::get<RecursiveTarget>()) {
    EXPECT_EQ(ctx->getOrLoadArchitecture<RecursiveTarget>(), nullptr);
  }
};

TEST(ArchitectureTest, RecursiveInitialization) {
  BIRContext ctx;
  unsigned errors = 0;
  ScopedDiagnosticHandler handler(&ctx, [&](Diagnostic &diag) {
    EXPECT_EQ(diag.getSeverity(), DiagnosticSeverity::Error);
    EXPECT_EQ(diag.str(), "recursive architecture initialization");
    ++errors;
  });
  auto *target = ctx.getOrLoadArchitecture<RecursiveTarget>();
  ASSERT_NE(target, nullptr);
  EXPECT_EQ(ctx.getOrLoadArchitecture<RecursiveTarget>(), target);
  EXPECT_EQ(errors, 1u);
}

TEST(ArchitectureTest, ValueUses) {
  BIRContext ctx;
  auto *arch = ctx.getOrLoadArchitecture<TestArchitecture>();
  Instruction *user = Instruction::create(
      InstructionState(InstructionName("test.user", &ctx), {arch->a, arch->a}));
  ASSERT_TRUE(succeeded(verify(user)));
  EXPECT_TRUE(arch->a.hasNUses(2));
  user->setOperand(1, arch->b);
  EXPECT_TRUE(arch->a.hasOneUse());
  EXPECT_TRUE(arch->b.hasOneUse());
  user->erase();
  EXPECT_TRUE(arch->a.use_empty());
  EXPECT_TRUE(arch->b.use_empty());
}
} // namespace
