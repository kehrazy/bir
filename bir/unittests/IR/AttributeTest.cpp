//===- AttributeTest.cpp - Tests for built-in attributes ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Builders.h"
#include "bir/IR/BuiltinAttributes.h"
#include "llvm/Support/raw_ostream.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(IntegerAttrTest, CorrectBitWidths) {
  BIRContext context;

  // Correct APInt width for i32.
  IntegerType i32 = IntegerType::get(&context, 32);
  IntegerAttr attr32 = IntegerAttr::get(i32, APInt(32, 42));
  EXPECT_EQ(attr32.getType(), i32);
  EXPECT_EQ(attr32.getValue().getBitWidth(), 32u);
  EXPECT_EQ(attr32.getInt(), 42);
}

TEST(IntegerAttrTest, SignedOverflow) {
  BIRContext context;
  Builder builder(&context);

  IntegerAttr attr8Neg = builder.getI8IntegerAttr(-1);
  EXPECT_EQ(attr8Neg.getInt(), -1);

  IntegerAttr attr16Neg = builder.getI16IntegerAttr(-1);
  EXPECT_EQ(attr16Neg.getInt(), -1);

  IntegerAttr attr32Neg = builder.getI32IntegerAttr(-1);
  EXPECT_EQ(attr32Neg.getInt(), -1);
}

#ifndef NDEBUG
TEST(IntegerAttrDeathTest, WrongBitWidthForIntegerType) {
  BIRContext context;
  IntegerType i32 = IntegerType::get(&context, 32);
  // APInt(8, 1) has bit width 8, but i32 requires 32.
  EXPECT_DEATH(IntegerAttr::get(i32, APInt(8, 1)),
               "APInt bit width must match integer type width");
}
#endif

TEST(IntegerAttrTest, WideInteger) {
  BIRContext ctx;
  Builder b(&ctx);
  auto type = b.getIntegerType(257);
  auto value = APInt::getOneBitSet(257, 256);
  auto attr = b.getIntegerAttr(type, value);
  EXPECT_EQ(attr.getValue(), value);
  EXPECT_EQ(attr, b.getIntegerAttr(type, value));
  EXPECT_NE(attr, b.getIntegerAttr(type, value + 1));
}

TEST(IntegerAttrTest, Print) {
  BIRContext ctx;
  Builder b(&ctx);
  std::string result;
  llvm::raw_string_ostream os(result);
  os << b.getI32IntegerAttr(4) << ", " << b.getI8IntegerAttr(-1) << ", ";
  b.getI64IntegerAttr(3).print(os, /*elideType=*/true);
  os << ", " << b.getIntegerAttr(b.getI1Type(), 1);
  EXPECT_EQ(result, "4 : i32, -1 : i8, 3, true");
}

TEST(StringAttrTest, Print) {
  BIRContext ctx;
  Builder b(&ctx);
  std::string result;
  llvm::raw_string_ostream os(result);
  os << b.getStringAttr("a\"b\\c") << ", "
     << StringAttr::get("d", b.getI32Type());
  EXPECT_EQ(result, R"("a\22b\\c", "d" : i32)");
}

TEST(StringAttrTest, Uniquing) {
  BIRContext ctx, other;
  Builder b(&ctx);
  auto name = b.getStringAttr(Twine("es") + "p");
  EXPECT_EQ(name.getValue(), "esp");
  EXPECT_EQ(name, b.getAttr<StringAttr>("esp"));
  EXPECT_EQ(name.getType(), b.getNoneType());
  EXPECT_NE(name, StringAttr::get("esp", b.getI32Type()));
  EXPECT_NE(name, StringAttr::get(&other, "esp"));
}

class TestLoc
    : public Attribute::AttrBase<TestLoc, LocationAttr, AttributeStorage,
                                 AttributeTrait::IsLocation> {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TestLoc)
  using Base::Base;
};

TEST(LocationTest, LocationTrait) {
  BIRContext ctx;
  Builder b(&ctx);
  Attribute loc = TestLoc::get(&ctx);
  EXPECT_TRUE(isa<LocationAttr>(loc));
  EXPECT_TRUE(isa<TestLoc>(cast<Location>(loc)));
  EXPECT_FALSE(isa<LocationAttr>(Attribute(b.getStringAttr("input"))));
  EXPECT_TRUE(isa<UnknownLoc>(b.getUnknownLoc()));
}

TEST(LocationTest, ByteRange) {
  BIRContext ctx;
  Builder b(&ctx);
  auto view = b.getStringAttr("payload");
  Location loc = ByteRangeLoc::get(&ctx, 64, 4, view);
  EXPECT_EQ(loc, ByteRangeLoc::get(&ctx, 64, 4, view));
  EXPECT_NE(loc, ByteRangeLoc::get(&ctx, 64, 4, b.getStringAttr("image")));
  EXPECT_NE(loc, ByteRangeLoc::get(&ctx, 64, 8, view));
  auto bytes = cast<ByteRangeLoc>(loc);
  EXPECT_EQ(bytes.getOffset(), 64u);
  EXPECT_EQ(bytes.getLength(), 4u);
  EXPECT_EQ(bytes.getView(), view);
  std::string result;
  llvm::raw_string_ostream(result) << loc;
  EXPECT_EQ(result, R"(loc(bytes<"payload", 0x40, 4>))");
}
} // namespace
