//===- AttributeTest.cpp - Tests for built-in attributes ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Builders.h"
#include "bir/IR/BuiltinAttributes.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/Support/raw_ostream.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(FloatAttrTest, BitwiseIdentity) {
  BIRContext ctx;
  Builder b(&ctx);
  auto type = b.getF32Type();
  EXPECT_NE(b.getFloatAttr(type, -0.0), b.getFloatAttr(type, 0.0));
  EXPECT_EQ(b.getFloatAttr(type, 1.0), b.getFloatAttr(type, APFloat(1.0f)));
  EXPECT_NE(b.getFloatAttr(type, 1.0), b.getFloatAttr(b.getF64Type(), 1.0));
  APFloat nan(APFloat::IEEEsingle(), APInt(32, 0x7fc00003));
  EXPECT_EQ(b.getFloatAttr(type, nan), b.getFloatAttr(type, nan));
  std::string text;
  llvm::raw_string_ostream(text)
      << b.getFloatAttr(type, 1.0) << ", " << b.getFloatAttr(type, nan);
  EXPECT_EQ(text, "1.0 : f32, 0x7FC00003 : f32");
}

TEST(DenseI32ArrayAttrTest, CopyAndUnique) {
  BIRContext ctx;
  Builder b(&ctx);
  SmallVector<int32_t> values = {1, 0, -1};
  auto array = b.getDenseI32ArrayAttr(values);
  values.clear();
  EXPECT_EQ(array, b.getDenseI32ArrayAttr({1, 0, -1}));
  EXPECT_NE(array, b.getDenseI32ArrayAttr({0, 1, -1}));
  EXPECT_EQ(array.asArrayRef(), ArrayRef<int32_t>({1, 0, -1}));
  std::string text;
  llvm::raw_string_ostream(text) << array << ", " << b.getDenseI32ArrayAttr({});
  EXPECT_EQ(text, "array<i32: 1, 0, -1>, array<i32>");
}

TEST(DenseI64ArrayAttrTest, CopyAndUnique) {
  BIRContext ctx;
  Builder b(&ctx);
  SmallVector<int64_t> values = {1, 0, -1};
  auto array = b.getDenseI64ArrayAttr(values);
  values.clear();
  EXPECT_EQ(array, b.getDenseI64ArrayAttr({1, 0, -1}));
  EXPECT_NE(array, b.getDenseI64ArrayAttr({0, 1, -1}));
  EXPECT_EQ(array.asArrayRef(), ArrayRef<int64_t>({1, 0, -1}));
  std::string text;
  llvm::raw_string_ostream(text) << array << ", " << b.getDenseI64ArrayAttr({});
  EXPECT_EQ(text, "array<i64: 1, 0, -1>, array<i64>");
}

TEST(NamedAttrListTest, TestAppendAssign) {
  BIRContext ctx;
  NamedAttrList attrs;
  Builder b(&ctx);

  attrs.append(b.getStringAttr("foo"), b.getStringAttr("bar"));
  attrs.append("baz", b.getStringAttr("boo"));

  {
    auto *it = attrs.begin();
    EXPECT_EQ(it->getName(), b.getStringAttr("foo"));
    EXPECT_EQ(it->getValue(), b.getStringAttr("bar"));
    ++it;
    EXPECT_EQ(it->getName(), b.getStringAttr("baz"));
    EXPECT_EQ(it->getValue(), b.getStringAttr("boo"));
  }

  attrs.append("foo", b.getStringAttr("zoo"));
  {
    auto dup = attrs.findDuplicate();
    ASSERT_TRUE(dup.has_value());
  }

  SmallVector<NamedAttribute> newAttrs = {
      b.getNamedAttr("foo", b.getStringAttr("f")),
      b.getNamedAttr("zoo", b.getStringAttr("z")),
  };
  attrs.assign(newAttrs);

  auto dup = attrs.findDuplicate();
  ASSERT_FALSE(dup.has_value());

  {
    auto *it = attrs.begin();
    EXPECT_EQ(it->getName(), b.getStringAttr("foo"));
    EXPECT_EQ(it->getValue(), b.getStringAttr("f"));
    ++it;
    EXPECT_EQ(it->getName(), b.getStringAttr("zoo"));
    EXPECT_EQ(it->getValue(), b.getStringAttr("z"));
  }

  attrs.assign({});
  ASSERT_TRUE(attrs.empty());
}

TEST(NamedAttrListTest, DictionaryUniquing) {
  BIRContext ctx;
  Builder b(&ctx);
  auto a = b.getNamedAttr("a", b.getI8IntegerAttr(1));
  auto z = b.getNamedAttr("z", b.getStringAttr("last"));
  auto dict = b.getDictionaryAttr({z, a});
  EXPECT_EQ(dict, b.getDictionaryAttr({a, z}));
  std::string result;
  llvm::raw_string_ostream(result) << dict;
  EXPECT_EQ(result, R"({a = 1 : i8, z = "last"})");
  EXPECT_EQ(dict.get("a"), a.getValue());
  EXPECT_EQ(dict.get(z.getName()), z.getValue());
  NamedAttrList list(dict);
  EXPECT_EQ(list.erase("a"), a.getValue());
  EXPECT_FALSE(list.getDictionary(&ctx).contains("a"));
  EXPECT_TRUE(dict.contains("a"));
  list.set("a", a.getValue());
  EXPECT_EQ(list.getDictionary(&ctx), dict);
  list.pop_back();
  EXPECT_FALSE(list.getDictionary(&ctx).contains("z"));
}

TEST(InstructionAttributeTest, AttributeStorage) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  InstructionState state(b.getUnknownLoc(), "test.producer");
  auto name = b.getStringAttr("test.effect");
  auto kind = b.getI8IntegerAttr(1);
  state.addAttribute(name, kind);
  auto *first = b.create(state);
  InstructionState moved(std::move(state));
  auto *second = b.create(moved);
  EXPECT_EQ(first->getAttrDictionary(), second->getAttrDictionary());
  EXPECT_EQ(first->getAttrOfType<IntegerAttr>("test.effect"), kind);
  EXPECT_FALSE(first->getAttrOfType<StringAttr>(name));
  first->setAttr(name, b.getStringAttr("changed"));
  EXPECT_TRUE(first->hasAttrOfType<StringAttr>("test.effect"));
  EXPECT_EQ(second->getAttr(name), kind);
  EXPECT_EQ(first->removeAttr(name), b.getStringAttr("changed"));
  EXPECT_FALSE(first->hasAttr(name));
  EXPECT_FALSE(first->removeAttr(name));
  first->setAttrs(second->getAttrs());
  EXPECT_EQ(first->getAttrDictionary(), second->getAttrDictionary());
}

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
  os << ", " << b.getIntegerAttr(b.getI1Type(), 0);
  EXPECT_EQ(result, "4 : i32, -1 : i8, 3, 1 : i1, 0 : i1");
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
