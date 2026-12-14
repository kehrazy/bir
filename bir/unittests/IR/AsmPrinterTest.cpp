//===- AsmPrinterTest.cpp - Expression printing ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TestArchitecture.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/OpImplementation.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
static std::string print(Instruction *op, OpPrintingFlags flags = {}) {
  std::string output;
  llvm::raw_string_ostream os(output);
  op->print(os, flags);
  return output;
}

TEST(InstructionPrintTest, NullOperand) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto input = Unknown::create(builder, builder.getI1Type());
  auto op = builder.load(input);
  input.getResult().dropAllUses();
  input->destroy();
  std::string output = print(op);
  EXPECT_NE(output.find("\"load\"(<<NULL VALUE>>)"), std::string::npos);
  EXPECT_NE(output.find("<<NULL TYPE>>"), std::string::npos);
}

TEST(InstructionPrintTest, GenericForm) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Value esp = ctx.getOrLoadArchitecture<test::TestArchitecture>()->esp;
  auto root = builder.store(esp, builder.load(esp) + 4);
  root->setLoc(ByteRangeLoc::get(&ctx, 64, 4));
  root->setAttr("test.tag", builder.getStringAttr("update"));
  EXPECT_EQ(
      print(root, OpPrintingFlags().printGenericOpForm().enableDebugInfo()),
      R"ir("store"(esp, "add"("load"(esp) : (i32) -> i32, "constant"() <{value = 4 : i32}> : () -> i32) : (i32, i32) -> i32) {test.tag = "update"} : (i32, i32) -> () loc(bytes<0x40, 4>))ir");
}

TEST(InstructionPrintTest, ResultNumber) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  InstructionState state(b.getUnknownLoc(), "test.split");
  state.addTypes({b.getI8Type(), b.getI32Type()});
  auto *split = b.create(state);
  std::string output;
  llvm::raw_string_ostream os(output);
  split->getResult(1).print(os);
  EXPECT_EQ(output, R"ir("test.split"() : () -> (i8, i32)#1)ir");
}

class TokenType : public Type::TypeBase<TokenType, Type, TypeStorage> {
public:
  using Base::Base;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TokenType)
  void print(AsmPrinter &printer) const { printer << "!test.token"; }
};

class PacketLoc
    : public Attribute::AttrBase<PacketLoc, LocationAttr, AttributeStorage,
                                 AttributeTrait::IsLocation> {
public:
  using Base::Base;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(PacketLoc)
  void print(AsmPrinter &printer) const { printer << "loc(#test.packet)"; }
};

TEST(InstructionPrintTest, CustomTypeAndLocation) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto root = Unknown::create(b, PacketLoc::get(&ctx), TokenType::get(&ctx));
  EXPECT_EQ(
      print(root, OpPrintingFlags().printGenericOpForm().enableDebugInfo()),
      R"ir("unknown"() : () -> !test.token loc(#test.packet))ir");
}

TEST(InstructionPrintTest, StreamTemporary) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value esp = ctx.getOrLoadArchitecture<test::TestArchitecture>()->esp;
  testing::internal::CaptureStderr();
  llvm::errs() << b.store(esp, esp + 4);
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "esp = esp + 4");

  std::string text;
  llvm::raw_string_ostream os(text);
  auto sum = b.add(esp, 4);
  os << sum << " = " << sum.getResult() << " = " << esp << " + 4";
  EXPECT_EQ(text, "esp + 4 = esp + 4 = esp + 4");
}

TEST(InstructionPrintTest, PrettyForm) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  Value esp = arch->esp;
  EXPECT_EQ(print(b.store(esp, esp + 4)), "esp = esp + 4");
  auto two = b.constant(b.getI32Type(), 2);
  auto sum = b.add(b.mul(two, 4), b.sub(two, 1));
  EXPECT_EQ(print(sum), "2 : i32 * 4 + (2 - 1)");
  EXPECT_EQ(print(b.sub(b.add(two, 3), 1)), "2 : i32 + 3 - 1");
  EXPECT_EQ(print(b.sub(two, b.sub(two, 1))), "2 : i32 - (2 - 1)");
  auto shared = b.add(arch->a, arch->b);
  auto root = b.mul(shared, shared);
  EXPECT_EQ(print(root), "(a + b) * (a + b)");
  shared.getRhsMutable().set(two);
  EXPECT_EQ(print(root), "(a + 2) * (a + 2)");
}

TEST(InstructionPrintTest, InfixAssembly) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto add = InstructionName::get<Add>(&ctx);
  auto mul = InstructionName::get<Mul>(&ctx);
  auto eq = InstructionName::get<Eq>(&ctx);
  EXPECT_EQ(OpAsmOpInterface::getAsmOperator(add), "+");
  EXPECT_LT(OpAsmOpInterface::getAsmPrecedence(add),
            OpAsmOpInterface::getAsmPrecedence(mul));
  EXPECT_EQ(OpAsmOpInterface::getAsmResultType(add, b.getI32Type()),
            b.getI32Type());
  EXPECT_EQ(OpAsmOpInterface::getAsmResultType(eq, b.getI32Type()),
            b.getI1Type());
}

TEST(InstructionPrintTest, Comparisons) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto sum = b.add(arch->a, 4);
  auto eq = b.eq(sum, arch->b);
  EXPECT_EQ(eq.getType(), b.getI1Type());
  EXPECT_EQ(print(eq), "a + 4 == b");
  EXPECT_EQ(print(b.slt(sum, arch->b)), "a + 4 s< b");
  EXPECT_EQ(print(b.ult(sum, arch->b)), "a + 4 u< b");
  EXPECT_EQ(print(b.add(eq, 1)), "(a + 4 == b) + 1");
}

TEST(InstructionPrintTest, Cycle) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto input = b.constant(b.getI32Type(), 1);
  auto sum = b.add(input, input);
  sum.getRhsMutable().set(sum);
  EXPECT_NE(print(sum).find("<<CYCLE>>"), std::string::npos);
}
} // namespace
