//===- OpPropertiesTest.cpp - Tests for operation properties --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
#include "bir/IR/OpDefinition.h"
#include "gtest/gtest.h"
#include <memory>
#include <vector>

using namespace bir;

namespace {
struct TestProperties {
  int a = -1;
  float b = -1.;
  std::vector<int64_t> array = {-33};
  std::shared_ptr<const std::string> label;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestProperties)
};

bool operator==(const TestProperties &lhs, const TestProperties &rhs) {
  return lhs.a == rhs.a && lhs.b == rhs.b && lhs.array == rhs.array &&
         lhs.label == rhs.label;
}

inline llvm::hash_code computeHash(const TestProperties &prop) {
  unsigned char const *p = reinterpret_cast<unsigned char const *>(&prop.b);
  ArrayRef<unsigned char> bBytes{p, sizeof(prop.b)};
  return llvm::hash_combine(prop.a, llvm::hash_combine_range(bBytes),
                            llvm::hash_combine_range(prop.array),
                            prop.label ? StringRef(*prop.label) : StringRef());
}

class OpWithProperties : public Op<OpWithProperties> {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(OpWithProperties)
  using Op::Op;
  using Properties = TestProperties;
  static StringRef getOperationName() {
    return "test_op_properties.op_with_properties";
  }
};

TEST(OpPropertiesTest, DefaultValues) {
  BIRContext context;
  InstructionState state(InstructionName::get<OpWithProperties>(&context));
  Instruction *op = Instruction::create(state);
  auto &prop = cast<OpWithProperties>(op).getProperties();
  EXPECT_EQ(prop.a, -1);
  EXPECT_EQ(prop.b, -1.);
  EXPECT_EQ(prop.array, (std::vector<int64_t>{-33}));
  EXPECT_GE(op->getPropertiesStorageSize(), sizeof(TestProperties));
  EXPECT_EQ(op->getPropertiesStorage().getTypeID(),
            TypeID::get<TestProperties>());
  op->erase();
}

TEST(OpPropertiesTest, getOrAddProperties) {
  BIRContext context;
  InstructionState state(InstructionName::get<OpWithProperties>(&context));
  TestProperties &prop = state.getOrAddProperties<TestProperties>();
  prop.a = 1;
  prop.b = 2;
  prop.array = {3, 4, 5};
  InstructionState moved(std::move(state));
  EXPECT_EQ(&moved.getOrAddProperties<TestProperties>(), &prop);
  Instruction *op = Instruction::create(moved);
  auto &copy = cast<OpWithProperties>(op).getProperties();
  EXPECT_NE(&copy, &prop);
  EXPECT_EQ(copy, prop);
  prop.array.clear();
  EXPECT_EQ(copy.array, (std::vector<int64_t>{3, 4, 5}));
  op->erase();
}

TEST(OpPropertiesTest, useProperties) {
  BIRContext context;
  auto name = InstructionName::get<OpWithProperties>(&context);
  TestProperties prop;
  prop.label = std::make_shared<const std::string>("esp");
  InstructionState state(name);
  state.useProperties(prop);
  EXPECT_EQ(&state.getOrAddProperties<TestProperties>(), &prop);
  Instruction *op = Instruction::create(state);
  EXPECT_EQ(prop.label.use_count(), 2);
  Instruction *copy = Instruction::create(InstructionState(name));
  copy->copyProperties(op->getPropertiesStorage());
  EXPECT_TRUE(name.compareOpProperties(copy->getPropertiesStorage(),
                                       op->getPropertiesStorage()));
  EXPECT_EQ(copy->hashProperties(), op->hashProperties());
  cast<OpWithProperties>(op).getProperties().a = 42;
  EXPECT_NE(copy->hashProperties(), op->hashProperties());
  copy->erase();
  op->erase();
  EXPECT_EQ(prop.label.use_count(), 1);
}

TEST(OpPropertiesTest, SetPropertiesFromAttr) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto constant = b.constant(b.getI32Type(), 1);
  auto value = b.getIntegerAttr(b.getI32Type(), 2);
  auto properties = DictionaryAttr::get(&ctx, {NamedAttribute("value", value)});
  ASSERT_TRUE(succeeded(constant->setPropertiesFromAttr(properties)));
  EXPECT_EQ(constant.getValue(), value);

  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(
      failed(constant->setPropertiesFromAttr(DictionaryAttr::get(&ctx, {}))));
  EXPECT_EQ(constant.getValue(), value);
}

TEST(OpPropertiesTest, withoutProperties) {
  BIRContext context;
  OpBuilder builder(&context);
  auto op = Unknown::create(builder, builder.getIntegerType(32));
  EXPECT_FALSE(op.hasProperties());
  EXPECT_FALSE(op->getPropertiesStorage());
  EXPECT_EQ(op->getPropertiesStorageSize(), 0);
}
} // namespace
