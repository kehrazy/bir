//===- ParserTest.cpp - BIR assembly parser tests -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Parser/Parser.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/Support/raw_ostream.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(ParserTest, Types) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  for (StringRef text :
       {"none", "i1", "i128", "ref<f32>", "vector<4x?xi8>", "() -> ()",
        "(i32, (i1) -> i8) -> ((i8) -> ())", "(i32) -> (f64, i32)",
        "ref<vector<?x?>>", "vector<4x2xf16>"}) {
    Type type = parseType(text, config);
    ASSERT_TRUE(type) << text.str();
    std::string result;
    llvm::raw_string_ostream os(result);
    type.print(os);
    EXPECT_EQ(result, text);
  }
}

TEST(ParserTest, InvalidTypes) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  for (StringRef text : {"", "i0", "i4294967296", "f8", "i8 i8", "()",
                         "(i8,) -> i1", "(i1) ->", "() -> () -> ()", "ref<i1",
                         "vector<0xi8>", "vector<2xref<i1>>", "vector<?>"})
    EXPECT_FALSE(parseType(text, config)) << text.str();
}

TEST(ParserTest, Attributes) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  for (StringRef text :
       {"1 : i1", "-128 : i8",
        "-170141183460469231731687303715884105728 : i128", "0x7FC00001 : f32",
        "0xFC00 : f16", "1.0e-30 : f32", "2.0e+12 : f64", "-0.0 : f64",
        "0.1 : f16", R"("a\00\22\\b" : i8)", "array<i64>",
        "array<i64: -1, 0, 3>",
        R"({tag = {"a b" = "value"}, lane = 0 : i32})"}) {
    Attribute attr = parseAttribute(text, config);
    ASSERT_TRUE(attr) << text.str();
    std::string result;
    llvm::raw_string_ostream os(result);
    attr.print(os);
    EXPECT_EQ(parseAttribute(result, config), attr) << result;
  }
}

TEST(ParserTest, ByteRange) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  auto loc = parseAttribute("loc(bytes<0xFFFFFFFFFFFFFFFF, 4>)", config);
  EXPECT_EQ(loc, ByteRangeLoc::get(&ctx, UINT64_MAX, 4));
  auto nested = parseAttribute("loc(bytes<42 : i64, 0x10, 8>)", config);
  auto view = parseAttribute("42 : i64", config);
  EXPECT_EQ(nested, ByteRangeLoc::get(&ctx, 16, 8, view));
  EXPECT_EQ(parseAttribute("loc(unknown)", config), UnknownLoc::get(&ctx));
}

TEST(ParserTest, InvalidAttributes) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  for (StringRef text : {"2 : i1", "-129 : i8", "256 : i8", "1.5 : i8",
                         "0x10000 : f16", "1e90 : f32", "1 : vector<2xi8>",
                         R"("\00\Z")", "{a = 1 : i1, a = 0 : i1}"})
    EXPECT_FALSE(parseAttribute(text, config)) << text.str();
}

TEST(ParserTest, ExpressionOccurrences) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  Block block;
  ASSERT_TRUE(succeeded(parseSourceString(R"bir(
    "store"(a, "add"("load"(a) : (i32) -> i32,
                     "load"(a) : (i32) -> i32) : (i32, i32) -> i32)
        : (i32, i32) -> () loc(bytes<0x40, 4>)
  )bir",
                                          &block, config)));
  auto store = cast<Store>(block.back());
  auto add = cast<Add>(store.getSource().getOwner());
  auto lhs = cast<Load>(add.getLhs().getOwner());
  auto rhs = cast<Load>(add.getRhs().getOwner());
  EXPECT_NE(lhs.getInstruction(), rhs.getInstruction());
  EXPECT_EQ(lhs.getSource(), store.getDestination());
  EXPECT_EQ(rhs.getSource(), store.getDestination());
  EXPECT_EQ(store.getLoc(), ByteRangeLoc::get(&ctx, 64, 4));
  EXPECT_TRUE(isa<UnknownLoc>(lhs.getLoc()));
}

TEST(ParserTest, RegionBlocks) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  config.allowUnregisteredDialects();
  Block block;
  ASSERT_TRUE(succeeded(parseSourceString(R"bir(
    "test.regions"() ({}, {^bb0:}, {
      ^bb0:
        "nop"() : () -> ()
      ^bb1:
        "store"(a, "load"(b) : (i8) -> i8) : (i8, i8) -> ()
    }) : () -> ()
  )bir",
                                          &block, config)));
  Instruction &op = block.back();
  EXPECT_TRUE(op.getRegion(0).empty());
  EXPECT_TRUE(llvm::hasSingleElement(op.getRegion(1)));
  EXPECT_TRUE(op.getRegion(1).front().empty());
  EXPECT_EQ(llvm::range_size(op.getRegion(2)), 2);
  EXPECT_EQ(llvm::range_size(op.getRegion(2).back()), 2);

  std::string text;
  llvm::raw_string_ostream os(text);
  op.print(os, OpPrintingFlags().printGenericOpForm());
  Block copy;
  ASSERT_TRUE(succeeded(parseSourceString(text, &copy, config)));
  EXPECT_TRUE(llvm::hasSingleElement(copy.back().getRegion(1)));
}

TEST(ParserTest, FailureDoesNotAppend) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  Block block;
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(parseSourceString(R"bir(
    "nop"() : () -> ()
    "load"("constant"() <{value = 1 : i8}> : () -> i8) : (i8) -> i32
  )bir",
                                       &block, config)));
  EXPECT_TRUE(block.empty());
}
} // namespace
