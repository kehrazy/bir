//===- SideEffectInterfacesTest.cpp - Unit tests for Resource hierarchy ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Interfaces/SideEffectInterfaces.h"
#include "TestOps.h"
#include "bir/IR/Verifier.h"
#include "llvm/Support/Casting.h"
#include "gtest/gtest.h"

using namespace bir;
using namespace bir::SideEffects;

namespace {
/// Custom resource hierarchy (root -> child -> grandchild) for testing.
struct TestRootResource : public Resource::Base<TestRootResource> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestRootResource)
  TestRootResource() = default;
  StringRef getName() const override { return "TestRoot"; }

protected:
  TestRootResource(TypeID id) : Base(id) {}
};

struct TestChildResource
    : public Resource::Base<TestChildResource, TestRootResource> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestChildResource)
  TestChildResource() = default;
  StringRef getName() const override { return "TestChild"; }
  Resource *getParent() const override { return TestRootResource::get(); }

protected:
  TestChildResource(TypeID id) : Base(id) {}
};

struct TestGrandchildResource
    : public Resource::Base<TestGrandchildResource, TestChildResource> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestGrandchildResource)
  StringRef getName() const override { return "TestGrandchild"; }
  Resource *getParent() const override { return TestChildResource::get(); }
};
} // namespace

TEST(SideEffectResourceTest, BuiltInHierarchyIsaCast) {
  EXPECT_TRUE(isa<DefaultResource>(DefaultResource::get()));
  EXPECT_TRUE(isa<DefaultResource>(AutomaticAllocationScopeResource::get()));
  EXPECT_FALSE(isa<AutomaticAllocationScopeResource>(DefaultResource::get()));

  // Each type has its own singleton; cast yields the child object as parent*
  EXPECT_NE(cast<DefaultResource>(AutomaticAllocationScopeResource::get()),
            nullptr);
  EXPECT_TRUE(isa<DefaultResource>(
      cast<DefaultResource>(AutomaticAllocationScopeResource::get())));

  EXPECT_NE(dyn_cast<DefaultResource>(AutomaticAllocationScopeResource::get()),
            nullptr);
  EXPECT_EQ(dyn_cast<AutomaticAllocationScopeResource>(DefaultResource::get()),
            nullptr);
}

TEST(SideEffectResourceTest, CustomHierarchyIsaCast) {
  // Root and child
  EXPECT_TRUE(isa<TestRootResource>(TestRootResource::get()));
  EXPECT_TRUE(isa<TestRootResource>(TestChildResource::get()));
  EXPECT_FALSE(isa<TestChildResource>(TestRootResource::get()));
  EXPECT_NE(cast<TestRootResource>(TestChildResource::get()), nullptr);

  // Grandchild isa root, child, and self
  EXPECT_TRUE(isa<TestRootResource>(TestGrandchildResource::get()));
  EXPECT_TRUE(isa<TestChildResource>(TestGrandchildResource::get()));
  EXPECT_TRUE(isa<TestGrandchildResource>(TestGrandchildResource::get()));

  // Root/child are not isa grandchild
  EXPECT_FALSE(isa<TestGrandchildResource>(TestRootResource::get()));
  EXPECT_FALSE(isa<TestGrandchildResource>(TestChildResource::get()));

  // Cast grandchild to root and child (each type has its own singleton)
  EXPECT_NE(cast<TestRootResource>(TestGrandchildResource::get()), nullptr);
  EXPECT_NE(cast<TestChildResource>(TestGrandchildResource::get()), nullptr);

  // dyn_cast
  EXPECT_EQ(dyn_cast<TestGrandchildResource>(TestRootResource::get()), nullptr);
  EXPECT_NE(dyn_cast<TestRootResource>(TestGrandchildResource::get()), nullptr);

  // getParent chain
  EXPECT_EQ(TestGrandchildResource::get()->getParent(),
            TestChildResource::get());
  EXPECT_EQ(TestChildResource::get()->getParent(), TestRootResource::get());
  EXPECT_EQ(TestRootResource::get()->getParent(), DefaultResource::get());
  EXPECT_EQ(DefaultResource::get()->getParent(), nullptr);

  // isSubresourceOf
  EXPECT_TRUE(
      TestGrandchildResource::get()->isSubresourceOf(TestRootResource::get()));
  EXPECT_TRUE(
      TestGrandchildResource::get()->isSubresourceOf(TestChildResource::get()));
  EXPECT_FALSE(
      TestRootResource::get()->isSubresourceOf(TestGrandchildResource::get()));

  // Custom hierarchy is a subresource of DefaultResource (the root).
  EXPECT_FALSE(TestRootResource::get()->isDisjointFrom(DefaultResource::get()));
  EXPECT_TRUE(TestRootResource::get()->isSubresourceOf(DefaultResource::get()));
  EXPECT_TRUE(
      TestGrandchildResource::get()->isSubresourceOf(DefaultResource::get()));
  EXPECT_FALSE(
      DefaultResource::get()->isSubresourceOf(TestRootResource::get()));
  EXPECT_FALSE(isa<TestRootResource>(DefaultResource::get()));
  EXPECT_EQ(dyn_cast<TestRootResource>(DefaultResource::get()), nullptr);
}

TEST(SideEffectResourceTest, DisjointnessAndGetParent) {
  EXPECT_EQ(DefaultResource::get()->getParent(), nullptr);
  EXPECT_EQ(AutomaticAllocationScopeResource::get()->getParent(),
            DefaultResource::get());
  // TestRootResource is a subresource of DefaultResource (the root),
  // so they are not disjoint.
  EXPECT_FALSE(DefaultResource::get()->isDisjointFrom(TestRootResource::get()));
  EXPECT_TRUE(TestRootResource::get()->isSubresourceOf(DefaultResource::get()));
  EXPECT_TRUE(
      TestChildResource::get()->isSubresourceOf(TestRootResource::get()));
  EXPECT_FALSE(
      TestRootResource::get()->isSubresourceOf(TestChildResource::get()));
}

TEST(MemoryEffectOpInterfaceTest, MixedArchitectures) {
  BIRContext context;
  OpBuilder builder(&context);
  auto *native = context.getOrLoadArchitecture<test::native::Target>();
  auto *bytecode = context.getOrLoadArchitecture<test::bytecode::Target>();
  Instruction *ops[] = {
      test::native::Write::create(builder, native->memory),
      test::bytecode::ReadLocal::create(builder, bytecode->local),
      test::native::CPUID::create(builder), test::Repeat::create(builder)};

  SmallVector<MemoryEffects::EffectInstance> effects;
  unsigned unknown = 0, pure = 0;
  for (Instruction *op : ops) {
    auto iface = dyn_cast<MemoryEffectOpInterface>(op);
    if (!iface)
      ++unknown;
    else if (iface.hasNoEffect())
      ++pure;
    else
      iface.getEffects(effects);
  }
  EXPECT_EQ(unknown, 1u);
  EXPECT_EQ(pure, 1u);
  ASSERT_EQ(effects.size(), 2u);
  EXPECT_TRUE(isa<MemoryEffects::Write>(effects[0].getEffect()));
  EXPECT_EQ(effects[0].getValue(), native->memory);
  EXPECT_TRUE(isa<MemoryEffects::Read>(effects[1].getEffect()));
  EXPECT_EQ(effects[1].getValue(), bytecode->local);
  EXPECT_TRUE(cast<MemoryEffectOpInterface>(ops[2]).hasNoEffect());
  EXPECT_FALSE(isa<MemoryEffectOpInterface>(ops[3]));
}

TEST(MemoryEffectOpInterfaceTest, StaticAndValueEffects) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::native::Target>();
  Value source = target->memory;
  auto copy = test::Copy::create(builder, source.getType(), {source, source});
  ASSERT_TRUE(succeeded(verify(copy)));
  SmallVector<MemoryEffects::EffectInstance> effects;
  cast<MemoryEffectOpInterface>(copy.getInstruction()).getEffects(effects);
  ASSERT_EQ(effects.size(), 4u);
  EXPECT_TRUE(isa<MemoryEffects::Read>(effects[0].getEffect()));
  EXPECT_FALSE(effects[0].getValue());
  EXPECT_EQ(effects[1].getEffectValue<OpOperand *>(), &copy->getOpOperand(0));
  EXPECT_EQ(effects[2].getEffectValue<OpOperand *>(), &copy->getOpOperand(1));
  EXPECT_TRUE(isa<MemoryEffects::Write>(effects[3].getEffect()));
  EXPECT_EQ(effects[3].getValue(), copy.getDest());
  EXPECT_EQ(effects[3].getStage(), 1);
  EXPECT_TRUE(effects[3].getEffectOnFullRegion());
}

namespace {
using test::StateResource;

struct InvalidChild : Resource::Base<InvalidChild> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(InvalidChild)
  StringRef getName() const override { return "child"; }
  Resource *getParent() const override { return StateResource::get(); }
};

struct CyclicResource : Resource::Base<CyclicResource> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(CyclicResource)
  StringRef getName() const override { return "cycle"; }
  Resource *getParent() const override { return get(); }
};

TEST(MemoryEffectOpInterfaceTest, InvalidResource) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Location loc = ByteRangeLoc::get(&ctx, 16, 2);
  Value memory = ctx.getOrLoadArchitecture<test::native::Target>()->memory;
  auto op = test::WriteState::create(builder, loc, memory);
  SmallVector<std::string> messages;
  ScopedDiagnosticHandler handler(&ctx, [&](Diagnostic &diag) {
    EXPECT_EQ(diag.getLocation(), loc);
    EXPECT_EQ(diag.getSeverity(), DiagnosticSeverity::Error);
    messages.push_back(diag.str());
  });

  EXPECT_FALSE(InvalidChild::get()->isSubresourceOf(StateResource::get()));
  EXPECT_FALSE(InvalidChild::get()->isDisjointFrom(TestRootResource::get()));
  EXPECT_TRUE(failed(InvalidChild::get()->verify(loc)));
  EXPECT_TRUE(failed(verify(op)));
  EXPECT_TRUE(failed(CyclicResource::get()->verify(loc)));
  EXPECT_TRUE(
      succeeded(verify(test::native::Write::create(builder, loc, memory))));
  ASSERT_EQ(messages.size(), 3u);
  EXPECT_EQ(messages[0],
            "addressable resource 'child' has non-addressable parent 'state'");
  EXPECT_EQ(messages[1],
            "non-addressable resource 'state' cannot have an associated value");
  EXPECT_EQ(messages[2], "cycle in resource hierarchy at 'cycle'");
}
} // namespace
