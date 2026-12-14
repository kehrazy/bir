//===- ParserTest.cpp - BIR assembly parser tests -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Parser/Parser.h"
#include "bir/AsmParser/AsmParser.h"
#include "bir/AsmParser/AsmParserState.h"
#include "bir/AsmParser/CodeComplete.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/Support/SourceMgr.h"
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

TEST(ParserTest, ParseSymbolPrefix) {
  BIRContext ctx;
  size_t numRead = 0;
  auto i16 = IntegerType::get(&ctx, 16);
  EXPECT_EQ(parseType("i16, i32", &ctx, &numRead), i16);
  EXPECT_EQ(numRead, 3u);
  EXPECT_EQ(parseAttribute("42, rest", &ctx, i16, &numRead),
            IntegerAttr::get(i16, 42));
  EXPECT_EQ(numRead, 2u);
  EXPECT_EQ(parseType(" i16 ", &ctx, nullptr, /*isKnownNullTerminated=*/true),
            i16);
}

TEST(ParserTest, ExternalResources) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  Block block;
  SmallVector<std::string> keys;
  config.attachResourceParser("test", [&](AsmParsedResourceEntry &entry) {
    keys.push_back(entry.getKey().str());
    auto value = entry.parseAsBool();
    EXPECT_TRUE(succeeded(value));
    return success(succeeded(value) && *value);
  });
  EXPECT_TRUE(succeeded(parseSourceString(
      "{-# external_resources: {test: {flag: true}} #-}", &block, config)));
  EXPECT_EQ(keys, SmallVector<std::string>({"flag"}));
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
        "array<i32: -2147483648, 0, 2147483647>", "array<i64: -1, 0, 3>",
        R"(@root::@"nested symbol")", "i32", "(i32) -> i1",
        "[[], i32, {nested = @mod::@func}, unit]",
        R"({tag = {"a b" = "value"}, lane = 0 : i32})"}) {
    Attribute attr = parseAttribute(text, config);
    ASSERT_TRUE(attr) << text.str();
    std::string result;
    llvm::raw_string_ostream os(result);
    attr.print(os);
    EXPECT_EQ(parseAttribute(result, config), attr) << result;
  }
}

TEST(ParserTest, SymbolReferences) {
  BIRContext ctx;
  auto symbol = cast<SymbolRefAttr>(parseAttribute("@a::@b::@c", &ctx));
  EXPECT_FALSE(isa<FlatSymbolRefAttr>(symbol));
  EXPECT_EQ(symbol.getRootReference().getValue(), "a");
  EXPECT_EQ(symbol.getLeafReference().getValue(), "c");
  auto nested = symbol.getNestedReferences();
  ASSERT_EQ(nested.size(), 2u);
  EXPECT_EQ(nested.front(), FlatSymbolRefAttr::get(&ctx, "b"));
  EXPECT_EQ(nested.back(), FlatSymbolRefAttr::get(&ctx, "c"));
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

TEST(ParserTest, AsmParserState) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  config.allowUnregisteredDialects();
  llvm::SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(llvm::MemoryBuffer::getMemBuffer(R"bir(
    !sig = () -> ()
    "test.regions"() ({
      ^entry:
        "test.br"()[^exit] : !sig
      ^exit:
        nop loc(#here)
    }) : !sig
    #here = loc(bytes<0x40, 4>)
  )bir"),
                               {});
  AsmParserState state;
  Block block;
  ASSERT_TRUE(succeeded(parseAsmSourceFile(sourceMgr, &block, config, &state)));
  auto text = [](SMRange range) {
    return StringRef(range.Start.getPointer(),
                     range.End.getPointer() - range.Start.getPointer());
  };
  ASSERT_EQ(llvm::range_size(state.getOpDefs()), 3u);
  auto *op = state.getOpDef(&block.back());
  ASSERT_TRUE(op);
  EXPECT_EQ(text(op->loc), "\"test.regions\"");
  EXPECT_TRUE(text(op->scopeLoc).ends_with("}) : !sig"));

  Block &exit = block.back().getRegion(0).back();
  auto *def = state.getBlockDef(&exit);
  ASSERT_TRUE(def);
  EXPECT_EQ(text(def->definition.loc), "^exit");
  ASSERT_EQ(def->definition.uses.size(), 1u);
  EXPECT_EQ(text(def->definition.uses.front()), "^exit");
  auto *sig = state.getTypeAliasDef("sig");
  ASSERT_TRUE(sig);
  EXPECT_EQ(text(sig->definition.loc), "!sig");
  EXPECT_EQ(sig->definition.uses.size(), 2u);
  auto *here = state.getAttributeAliasDef("here");
  ASSERT_TRUE(here);
  EXPECT_EQ(text(here->definition.loc), "#here");
  ASSERT_EQ(here->definition.uses.size(), 1u);
  EXPECT_EQ(text(here->definition.uses.front()), "#here");
  EXPECT_EQ(here->value, ByteRangeLoc::get(&ctx, 64, 4));
}

struct TestCodeCompleteContext : AsmParserCodeCompleteContext {
  explicit TestCodeCompleteContext(SMLoc loc)
      : AsmParserCodeCompleteContext(loc) {}
  void completeDialectName(StringRef) override { dialect = true; }
  void completeOperationName(StringRef name) override {
    operation = name.str();
  }
  void appendBlockCompletion(StringRef name) override {
    blocks.push_back(name.str());
  }
  void completeExpectedTokens(ArrayRef<StringRef>, bool) override {}
  void completeAttribute(const llvm::StringMap<Attribute> &) override {}
  void completeType(const llvm::StringMap<Type> &) override {}
  void completeDialectAttributeOrAlias(
      const llvm::StringMap<Attribute> &aliases) override {
    for (auto &entry : aliases)
      attributes.push_back(entry.getKey().str());
  }
  void
  completeDialectTypeOrAlias(const llvm::StringMap<Type> &aliases) override {
    for (auto &entry : aliases)
      types.push_back(entry.getKey().str());
  }
  bool dialect = false;
  std::string operation;
  SmallVector<std::string> attributes, types, blocks;
};

TEST(ParserTest, CodeCompletion) {
  BIRContext ctx;
  ParserConfig config(&ctx);
  config.allowUnregisteredDialects();
  auto complete = [&](StringRef source) {
    llvm::SourceMgr sourceMgr;
    sourceMgr.AddNewSourceBuffer(llvm::MemoryBuffer::getMemBuffer(source), {});
    TestCodeCompleteContext completion(SMLoc::getFromPointer(source.end()));
    Block block;
    EXPECT_TRUE(failed(
        parseAsmSourceFile(sourceMgr, &block, config, nullptr, &completion)));
    EXPECT_TRUE(block.empty());
    return completion;
  };
  EXPECT_TRUE(complete("").dialect);
  EXPECT_EQ(complete("test.").operation, "test");
  EXPECT_EQ(complete("\"test.").operation, "test");
  EXPECT_EQ(complete("!sig = () -> ()\n\"nop\"() : !").types,
            SmallVector<std::string>({"sig"}));
  EXPECT_EQ(complete("#a = unit\nnop {key = #").attributes,
            SmallVector<std::string>({"a"}));
  EXPECT_EQ(complete("\"test.region\"() ({ ^entry: \"test.br\"()[^").blocks,
            SmallVector<std::string>({"^entry"}));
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
