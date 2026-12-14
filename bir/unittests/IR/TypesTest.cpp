//===- TypesTest.cpp - Tests for expression result types ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Builders.h"
#include "bir/IR/BuiltinTypes.h"
#include "gtest/gtest.h"

#include "TestTypeInterfaces.h.inc"

#include "TestTypeInterfaces.cpp.inc"

using namespace bir;

namespace {
TEST(FloatTypeTest, ElementType) {
  BIRContext ctx;
  Builder b(&ctx);
  auto type = b.getVectorType({8}, b.getF32Type());
  EXPECT_TRUE(isFloatLike(type));
  EXPECT_FALSE(isBitsLike(type));
  EXPECT_EQ(getMaskType(type), b.getVectorType({8}, b.getI1Type()));
  EXPECT_TRUE(haveSameBitWidth(type, b.getIntegerType(256)));
  EXPECT_NE(b.getF16Type(), b.getF64Type());
  std::string text;
  llvm::raw_string_ostream(text) << type;
  EXPECT_EQ(text, "vector<8xf32>");
}

struct LeafType;

struct MiddleType : Type::TypeBase<MiddleType, Type, TypeStorage> {
  using Base::Base;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(MiddleType)

  static bool classof(Type ty) {
    return ty.getTypeID() == TypeID::get<LeafType>() || Base::classof(ty);
  }
};

struct LeafType : Type::TypeBase<LeafType, MiddleType, TypeStorage> {
  using Base::Base;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(LeafType)
};

TEST(Type, Casting) {
  BIRContext ctx;

  Type intTy = IntegerType::get(&ctx, 8);
  Type nullTy;
  MiddleType middleTy = MiddleType::get(&ctx);
  MiddleType leafTy = LeafType::get(&ctx);
  Type leaf2Ty = LeafType::get(&ctx);

  EXPECT_TRUE(isa<IntegerType>(intTy));
  EXPECT_FALSE(isa<NoneType>(intTy));
  EXPECT_FALSE(llvm::isa_and_present<IntegerType>(nullTy));
  EXPECT_TRUE(isa<MiddleType>(middleTy));
  EXPECT_FALSE(isa<LeafType>(middleTy));
  EXPECT_TRUE(isa<MiddleType>(leafTy));
  EXPECT_TRUE(isa<LeafType>(leaf2Ty));
  EXPECT_TRUE(isa<LeafType>(leafTy));

  EXPECT_TRUE(static_cast<bool>(dyn_cast<IntegerType>(intTy)));
  EXPECT_FALSE(static_cast<bool>(dyn_cast<NoneType>(intTy)));
  EXPECT_FALSE(static_cast<bool>(llvm::cast_if_present<NoneType>(nullTy)));
  EXPECT_FALSE(static_cast<bool>(dyn_cast_if_present<IntegerType>(nullTy)));

  EXPECT_EQ(8u, cast<IntegerType>(intTy).getWidth());
}

class AddressType : public Type::TypeBase<AddressType, Type, TypeStorage,
                                          test::BitWidthInterface::Trait> {
public:
  using Base::Base;
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(AddressType)
  unsigned getBitWidth() const { return 64; }
};

TEST(Type, Interface) {
  BIRContext ctx;
  Type address = AddressType::get(&ctx);
  EXPECT_TRUE(address.hasTrait<test::BitWidthInterface::Trait>());
  auto width = dyn_cast<test::BitWidthInterface>(address);
  ASSERT_TRUE(width);
  EXPECT_EQ(width.getBitWidth(), 64u);
  EXPECT_FALSE(isa<test::BitWidthInterface>(Type(NoneType::get(&ctx))));
}

TEST(Type, AbstractType) {
  BIRContext ctx, other;
  Type i8 = IntegerType::get(&ctx, 8);
  Type i32 = IntegerType::get(&ctx, 32);
  Type foreign = IntegerType::get(&other, 8);
  EXPECT_EQ(&i8.getAbstractType(), &i32.getAbstractType());
  EXPECT_NE(&i8.getAbstractType(), &foreign.getAbstractType());
  EXPECT_EQ(i8.getAbstractType().getContext(), &ctx);
  EXPECT_EQ(i8.getAbstractType().getTypeID(), TypeID::get<IntegerType>());
}

TEST(TypesTest, BuiltinTypeBuilders) {
  BIRContext ctx;
  Builder builder(&ctx);
  EXPECT_EQ(builder.getNoneType(), builder.getType<NoneType>());
  EXPECT_EQ(builder.getI1Type(), builder.getIntegerType(1));
  EXPECT_EQ(builder.getI2Type(), builder.getIntegerType(2));
  EXPECT_EQ(builder.getI4Type(), builder.getIntegerType(4));
  EXPECT_EQ(builder.getI8Type(), builder.getIntegerType(8));
  EXPECT_EQ(builder.getI16Type(), builder.getIntegerType(16));
  EXPECT_EQ(builder.getI32Type(), builder.getIntegerType(32));
  EXPECT_EQ(builder.getI64Type(), builder.getType<IntegerType>(64));
}

TEST(TypesTest, UniqueIntegerWidthsPerContext) {
  BIRContext first, second;
  Type type = IntegerType::get(&first, 37);
  EXPECT_EQ(type.getContext(), &first);
  EXPECT_EQ(cast<IntegerType>(type).getWidth(), 37u);
  EXPECT_EQ(type, IntegerType::get(&first, 37));
  EXPECT_NE(type, IntegerType::get(&first, 38));
  EXPECT_NE(type, IntegerType::get(&second, 37));
}
} // namespace
