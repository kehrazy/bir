//===- X86VectorTest.cpp - X86 vector instruction tests -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
class X86VectorTest : public testing::Test {
protected:
  BIRContext ctx;
  OpBuilder b{&ctx};
  X86 *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);

  FailureOr<Instruction *> lift(ArrayRef<uint8_t> bytes) {
    auto inst = target->decode(bytes, 0x1000);
    if (failed(inst))
      return failure();
    auto result = inst->lift(b);
    if (failed(result) || failed(verify(*result)))
      return failure();
    EXPECT_EQ((*result)->getLoc(), inst->loc);
    return result;
  }
};

TEST_F(X86VectorTest, PackedAbsoluteDwords) {
  auto check = [&](ArrayRef<uint8_t> bytes, unsigned lanes) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    ASSERT_TRUE(bits.getInput().getOwner<Select>());
    EXPECT_EQ(bits.getInput().getType(),
              b.getVectorType({lanes}, b.getI32Type()));
  };
  check({0x0f, 0x38, 0x1e, 0x00}, 2);
  check({0x66, 0x0f, 0x38, 0x1e, 0xc1}, 4);
}

TEST_F(X86VectorTest, ReverseBytes) {
  auto check = [&](ArrayRef<uint8_t> bytes, ArrayRef<int64_t> order) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto swap = bits.getInput().getOwner<vector::Shuffle>();
    ASSERT_TRUE(swap);
    EXPECT_EQ(swap.getMask(), order);
    EXPECT_EQ(swap.getV1(), swap.getV2());
    EXPECT_TRUE(swap.getV1().getOwner<Bitcast>().getInput().getOwner<Load>());
  };
  check({0x48, 0x0f, 0xc8}, {7, 6, 5, 4, 3, 2, 1, 0});
  check({0x0f, 0x38, 0xf0, 0x00}, {3, 2, 1, 0});
  check({0x66, 0x0f, 0x38, 0xf1, 0x00}, {1, 0});
}

TEST_F(X86VectorTest, TransferLowBits) {
  auto check = [&](ArrayRef<uint8_t> bytes, Value dest, Value src) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto store = cast<Store>(*root);
    EXPECT_EQ(store.getDestination(), dest);
    Value value = store.getSource();
    if (auto ext = value.getOwner<ZExt>())
      value = ext.getInput();
    if (auto low = value.getOwner<Trunc>())
      value = low.getInput();
    EXPECT_EQ(value.getOwner<Load>().getSource(), src);
  };
  check({0x66, 0x0f, 0x6e, 0xc3}, target->xmm0, target->ebx);
  check({0x66, 0x48, 0x0f, 0x7e, 0xc3}, target->rbx, target->xmm0);
  check({0xf2, 0x0f, 0xd6, 0xc0}, target->mm0, target->xmm0);
  check({0xf3, 0x0f, 0xd6, 0xc0}, target->xmm0, target->mm0);
  auto word = lift({0x62, 0x45, 0x7d, 0x08, 0x6e, 0x31});
  ASSERT_TRUE(succeeded(word));
  auto ext = cast<Store>(*word).getSource().getOwner<ZExt>();
  EXPECT_EQ(ext.getInput().getType(), b.getI16Type());
}

TEST_F(X86VectorTest, TransferControlStatus) {
  auto read = lift({0x0f, 0xae, 0x10});
  ASSERT_TRUE(succeeded(read));
  auto store = cast<Store>(*read);
  EXPECT_EQ(store.getDestination(), target->mxcsr);
  EXPECT_TRUE(store.getSource().getOwner<Load>().getSource().getOwner<Deref>());
  auto write = lift({0xc5, 0xf8, 0xae, 0x18});
  ASSERT_TRUE(succeeded(write));
  store = cast<Store>(*write);
  EXPECT_TRUE(store.getDestination().getOwner<Deref>());
  EXPECT_EQ(store.getSource().getOwner<Load>().getSource(), target->mxcsr);
}

TEST_F(X86VectorTest, NarrowingMoves) {
  auto root = lift({0x62, 0x02, 0x7e, 0x0c, 0x32, 0xe8});
  ASSERT_TRUE(succeeded(root));
  auto cleared = cast<Store>(*root).getSource().getOwner<ZExt>();
  auto bits = cleared.getInput().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<Select>();
  EXPECT_EQ(merge.getCondition().getType(),
            b.getVectorType({2}, b.getI1Type()));
  auto trunc = merge.getTrueValue().getOwner<Trunc>();
  EXPECT_EQ(trunc.getType(), b.getVectorType({2}, b.getI8Type()));
  EXPECT_EQ(trunc.getInput().getType(), b.getVectorType({2}, b.getI64Type()));

  auto check = [&](uint8_t opcode, int64_t min) {
    auto root = lift({0x62, 0xf2, 0x7e, 0x09, opcode, 0x0f});
    ASSERT_TRUE(succeeded(root));
    auto store = cast<vector::MaskedStore>(*root);
    EXPECT_EQ(store.getMask().getType(), b.getVectorType({4}, b.getI1Type()));
    auto trunc = store.getValueToStore().getOwner<Trunc>();
    auto clamp = trunc.getInput().getOwner<Select>();
    auto type = b.getVectorType({4}, b.getI32Type());
    EXPECT_EQ(clamp.getType(), type);
    if (!min) {
      EXPECT_TRUE(clamp.getCondition().getOwner<ULt>());
      EXPECT_EQ(clamp.getTrueValue().getOwner<Constant>().getValue(),
                b.getI32IntegerAttr(255));
      return;
    }
    auto lower = clamp.getFalseValue().getOwner<Select>();
    EXPECT_TRUE(lower.getCondition().getOwner<SLt>());
    EXPECT_EQ(lower.getTrueValue().getOwner<Constant>().getValue(),
              b.getI32IntegerAttr(min));
    EXPECT_EQ(clamp.getTrueValue().getOwner<Constant>().getValue(),
              b.getI32IntegerAttr(127));
  };
  check(0x11, 0);
  check(0x21, -128);
  check(0x41, -127);
}

TEST_F(X86VectorTest, MoveMaskBits) {
  auto check = [&](ArrayRef<uint8_t> bytes, unsigned lanes) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    Value mask = cast<Store>(*root).getSource();
    if (auto ext = mask.getOwner<ZExt>())
      mask = ext.getInput();
    EXPECT_EQ(mask.getType(), b.getIntegerType(lanes));
    auto sign = mask.getOwner<Bitcast>().getInput().getOwner<SLt>();
    EXPECT_EQ(sign.getType(), b.getVectorType({lanes}, b.getI1Type()));
  };
  check({0x0f, 0x50, 0xc0}, 4);
  check({0x0f, 0xd7, 0xc0}, 8);
  check({0xc4, 0x41, 0x79, 0xd7, 0xef}, 16);
  check({0x62, 0x92, 0x7e, 0x48, 0x29, 0xec}, 64);
  check({0x62, 0x92, 0xfe, 0x08, 0x39, 0xec}, 2);

  auto expand = lift({0x62, 0x62, 0xfe, 0x28, 0x38, 0xf2});
  ASSERT_TRUE(succeeded(expand));
  auto bits = cast<Store>(*expand).getSource().getOwner<Bitcast>();
  auto sign = bits.getInput().getOwner<SExt>();
  EXPECT_EQ(sign.getType(), b.getVectorType({4}, b.getI64Type()));
  EXPECT_EQ(sign.getInput().getType(), b.getVectorType({4}, b.getI1Type()));
}

TEST_F(X86VectorTest, PackedAverage) {
  auto root = lift({0x0f, 0xe0, 0x00});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto average = bits.getInput().getOwner<Sub>();
  EXPECT_EQ(average.getType(), b.getVectorType({8}, b.getI8Type()));
  auto pair = average.getLhs().getOwner<Or>();
  auto different = average.getRhs().getOwner<LShr>().getLhs().getOwner<Xor>();
  EXPECT_EQ(pair.getLhs(), different.getLhs());
  EXPECT_EQ(pair.getRhs(), different.getRhs());
}

TEST_F(X86VectorTest, HighProduct) {
  auto rounded = lift({0x0f, 0x38, 0x0b, 0x00});
  ASSERT_TRUE(succeeded(rounded));
  auto bits = cast<Store>(*rounded).getSource().getOwner<Bitcast>();
  auto shift = bits.getInput().getOwner<Trunc>().getInput().getOwner<LShr>();
  EXPECT_EQ(shift.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(15));
  auto add = shift.getLhs().getOwner<Add>();
  EXPECT_EQ(add.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(16384));
  auto product = add.getLhs().getOwner<Mul>();
  EXPECT_EQ(product.getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_TRUE(product.getLhs().getOwner<SExt>());
  auto even = lift({0x62, 0x21, 0xa5, 0x20, 0xf4, 0xf2});
  ASSERT_TRUE(succeeded(even));
  bits = cast<Store>(*even).getSource().getOwner<Bitcast>();
  product = bits.getInput().getOwner<Mul>();
  EXPECT_EQ(product.getType(), b.getVectorType({4}, b.getI64Type()));
  auto low = product.getLhs().getOwner<ZExt>().getInput().getOwner<Trunc>();
  EXPECT_EQ(low.getType(), b.getVectorType({4}, b.getI32Type()));
}

TEST_F(X86VectorTest, ByteGroups) {
  auto shift = lift({0xc5, 0xfd, 0x73, 0xf9, 0x03});
  ASSERT_TRUE(succeeded(shift));
  auto bits = cast<Store>(*shift).getSource().getOwner<Bitcast>();
  auto indices = *bits.getInput().getOwner<vector::Shuffle>().getMask();
  EXPECT_EQ(indices.take_front(5), ArrayRef<int64_t>({32, 32, 32, 0, 1}));
  EXPECT_EQ(indices.slice(15, 5), ArrayRef<int64_t>({12, 32, 32, 32, 16}));

  auto check = [&](uint8_t offset, ArrayRef<int64_t> expected) {
    auto root = lift({0x0f, 0x3a, 0x0f, 0xc1, offset});
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto align = bits.getInput().getOwner<vector::Shuffle>();
    EXPECT_EQ(align.getMask(), expected);
    if (offset >= 8)
      EXPECT_TRUE(align.getV2().getOwner<Constant>());
  };
  check(5, {5, 6, 7, 8, 9, 10, 11, 12});
  check(12, {4, 5, 6, 7, 8, 9, 10, 11});
  check(255, {8, 9, 10, 11, 12, 13, 14, 15});
  auto wide = lift({0x62, 0xf3, 0x75, 0x48, 0x03, 0xc2, 0x15});
  ASSERT_TRUE(succeeded(wide));
  bits = cast<Store>(*wide).getSource().getOwner<Bitcast>();
  indices = *bits.getInput().getOwner<vector::Shuffle>().getMask();
  EXPECT_EQ(indices.front(), 5);
  EXPECT_EQ(indices.back(), 20);
}

TEST_F(X86VectorTest, HorizontalArithmetic) {
  auto root = lift({0xc5, 0xf7, 0x7c, 0xc2});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto add = bits.getInput().getOwner<Add>();
  ASSERT_TRUE(add);
  EXPECT_EQ(add.getType(), b.getVectorType({8}, b.getF32Type()));
  EXPECT_TRUE(add.getRoundingMode());
  auto even = add.getLhs().getOwner<vector::Shuffle>();
  auto odd = add.getRhs().getOwner<vector::Shuffle>();
  EXPECT_EQ(even.getMask(), ArrayRef<int64_t>({0, 2, 8, 10, 4, 6, 12, 14}));
  EXPECT_EQ(odd.getMask(), ArrayRef<int64_t>({1, 3, 9, 11, 5, 7, 13, 15}));
  EXPECT_EQ(even.getV1(), odd.getV1());
  EXPECT_EQ(even.getV2(), odd.getV2());
  auto saturate = lift({0x0f, 0x38, 0x03, 0x00});
  ASSERT_TRUE(succeeded(saturate));
  bits = cast<Store>(*saturate).getSource().getOwner<Bitcast>();
  EXPECT_TRUE(bits.getInput().getOwner<Select>());
  EXPECT_EQ(bits.getInput().getType(), b.getVectorType({4}, b.getI16Type()));
  auto alternate = lift({0x66, 0x0f, 0xd0, 0x00});
  ASSERT_TRUE(succeeded(alternate));
  bits = cast<Store>(*alternate).getSource().getOwner<Bitcast>();
  add = bits.getInput().getOwner<Add>();
  EXPECT_EQ(add.getRhs().getOwner<vector::Shuffle>().getMask(),
            ArrayRef<int64_t>({2, 1}));
}

TEST_F(X86VectorTest, WideningReduction) {
  auto root = lift({0x8f, 0x49, 0x78, 0xc3, 0xff});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  Value value = bits.getInput();
  for (int64_t count : {2, 4, 8}) {
    EXPECT_EQ(value.getType(), b.getVectorType({count}, b.getI64Type()));
    auto sum = value.getOwner<Add>();
    auto even = sum.getLhs().getOwner<vector::Shuffle>();
    auto odd = sum.getRhs().getOwner<vector::Shuffle>();
    EXPECT_EQ(even.getV1(), odd.getV1());
    EXPECT_EQ(even.getMask()->front(), 0);
    EXPECT_EQ(odd.getMask()->front(), 1);
    value = even.getV1();
  }
  EXPECT_TRUE(value.getOwner<SExt>());
  auto diff = lift({0x8f, 0x49, 0x78, 0xe1, 0xff});
  ASSERT_TRUE(succeeded(diff));
  bits = cast<Store>(*diff).getSource().getOwner<Bitcast>();
  EXPECT_TRUE(bits.getInput().getOwner<Sub>());
}

TEST_F(X86VectorTest, MultiplyAdjacent) {
  auto root = lift({0x62, 0x02, 0x2d, 0x20, 0x04, 0xf2});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto clamp = bits.getInput().getOwner<Select>();
  auto sum = clamp.getFalseValue().getOwner<Add>();
  EXPECT_EQ(sum.getType(), b.getVectorType({16}, b.getI16Type()));
  auto product =
      sum.getLhs().getOwner<vector::Shuffle>().getV1().getOwner<Mul>();
  EXPECT_TRUE(product.getLhs().getOwner<ZExt>());
  EXPECT_TRUE(product.getRhs().getOwner<SExt>());
  auto words = lift({0x0f, 0xf5, 0x00});
  ASSERT_TRUE(succeeded(words));
  bits = cast<Store>(*words).getSource().getOwner<Bitcast>();
  EXPECT_TRUE(bits.getInput().getOwner<Add>());
  EXPECT_EQ(bits.getInput().getType(), b.getVectorType({2}, b.getI32Type()));
}

TEST_F(X86VectorTest, XOPComparison) {
  for (uint8_t code = 0; code < 8; ++code) {
    auto root = lift({0x8f, 0x48, 0x00, 0xec, 0xff, code});
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto select = bits.getInput().getOwner<Select>();
    EXPECT_EQ(select.getType(), b.getVectorType({16}, b.getI8Type()));
    if (code == 0)
      EXPECT_TRUE(select.getCondition().getOwner<ULt>());
    if (code == 4)
      EXPECT_TRUE(select.getCondition().getOwner<Eq>());
  }
}

TEST_F(X86VectorTest, VariableBlend) {
  auto root = lift({0x66, 0x0f, 0x38, 0x10, 0x00});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto sign = select.getCondition().getOwner<SLt>();
  EXPECT_EQ(sign.getType(), b.getVectorType({16}, b.getI1Type()));
  EXPECT_EQ(
      sign.getLhs().getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
      target->xmm0);
  EXPECT_TRUE(select.getTrueValue().getOwner<Load>());
  auto bitwise = lift({0x8f, 0x48, 0x00, 0xa2, 0xff, 0xf0});
  ASSERT_TRUE(succeeded(bitwise));
  bits = cast<Store>(*bitwise).getSource().getOwner<Bitcast>();
  EXPECT_EQ(bits.getInput().getOwner<Select>().getType(),
            b.getVectorType({128}, b.getI1Type()));
}

TEST_F(X86VectorTest, TernaryLogic) {
  for (uint8_t table : {0x01, 0x96, 0xca, 0xfe}) {
    auto root = lift({0x62, 0x03, 0x65, 0x01, 0x25, 0xd9, table});
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto merge = bits.getInput().getOwner<Select>();
    Value logic = merge.getTrueValue().getOwner<Bitcast>().getInput();
    EXPECT_EQ(
        logic.getOwner<Select>().getCondition().getOwner<Bitcast>().getInput(),
        merge.getFalseValue());
    for (unsigned index = 0; index < 8; ++index) {
      Value value = logic;
      for (unsigned bit : {4, 2, 1}) {
        auto select = value.getOwner<Select>();
        value = (index & bit) ? select.getTrueValue() : select.getFalseValue();
      }
      EXPECT_EQ(value.getOwner<Constant>().getValue(),
                b.getIntegerAttr(b.getI1Type(), (table >> index) & 1));
    }
  }
}

TEST_F(X86VectorTest, MoveHalves) {
  auto check = [&](ArrayRef<uint8_t> bytes, ArrayRef<int64_t> order) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    EXPECT_EQ(bits.getInput().getOwner<vector::Shuffle>().getMask(), order);
  };
  check({0x0f, 0x12, 0xc1}, {3, 1});
  check({0x0f, 0x16, 0xc1}, {0, 2});
  check({0x66, 0x0f, 0x12, 0x00}, {2, 1});
  check({0x66, 0x0f, 0x16, 0x00}, {0, 2});
  check({0x0f, 0x17, 0x00}, {1});
  check({0x62, 0x61, 0x7c, 0x08, 0x13, 0x19}, {0});
  check({0xf3, 0x0f, 0x12, 0x00}, {0, 0, 2, 2});
  check({0x62, 0x81, 0x7e, 0x28, 0x16, 0xd0}, {1, 1, 3, 3, 5, 5, 7, 7});
  auto duplicate = lift({0xf2, 0x0f, 0x12, 0x00});
  ASSERT_TRUE(succeeded(duplicate));
  auto bits = cast<Store>(*duplicate).getSource().getOwner<Bitcast>();
  auto splat = bits.getInput().getOwner<vector::Broadcast>();
  EXPECT_EQ(splat.getSource().getType(), b.getI64Type());
}

TEST_F(X86VectorTest, ExtractElement) {
  auto byte = lift({0x66, 0x0f, 0x3a, 0x14, 0xc3, 0xfe});
  ASSERT_TRUE(succeeded(byte));
  auto ext = cast<Store>(*byte).getSource().getOwner<ZExt>();
  auto bits = ext.getInput().getOwner<Bitcast>();
  EXPECT_EQ(bits.getType(), b.getI8Type());
  EXPECT_EQ(bits.getInput().getOwner<vector::Shuffle>().getMask()->front(), 14);
  auto word = lift({0x62, 0x63, 0x7d, 0x08, 0x15, 0x21, 0x7b});
  ASSERT_TRUE(succeeded(word));
  auto store = cast<Store>(*word);
  EXPECT_EQ(store.getSource().getType(), b.getI16Type());
  EXPECT_TRUE(store.getDestination().getOwner<Deref>());
}

TEST_F(X86VectorTest, InsertElement) {
  auto byte = lift({0x62, 0x43, 0x35, 0x00, 0x20, 0xcd, 0x7b});
  ASSERT_TRUE(succeeded(byte));
  auto bits = cast<Store>(*byte).getSource().getOwner<Bitcast>();
  auto insert = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ((*insert.getMask())[11], 16);
  EXPECT_EQ(insert.getV2().getType(), b.getVectorType({1}, b.getI8Type()));
  auto memory = lift({0x66, 0x0f, 0x3a, 0x21, 0x00, 0xe9});
  ASSERT_TRUE(succeeded(memory));
  bits = cast<Store>(*memory).getSource().getOwner<Bitcast>();
  auto clear = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(clear.getMask(), ArrayRef<int64_t>({4, 1, 2, 4}));
  EXPECT_EQ(clear.getV1().getOwner<vector::Shuffle>().getMask(),
            ArrayRef<int64_t>({0, 1, 4, 3}));
}

TEST_F(X86VectorTest, TransferSubvector) {
  auto extract = lift({0x62, 0x13, 0x7d, 0x49, 0x39, 0xe5, 0x7b});
  ASSERT_TRUE(succeeded(extract));
  auto bits = cast<Store>(*extract).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto group = select.getTrueValue().getOwner<vector::Shuffle>();
  EXPECT_EQ(group.getMask(), ArrayRef<int64_t>({12, 13, 14, 15}));
  EXPECT_EQ(select.getCondition().getType(),
            b.getVectorType({4}, b.getI1Type()));
  auto insert = lift({0x62, 0xa3, 0xd5, 0x49, 0x3a, 0xd7, 0x7b});
  ASSERT_TRUE(succeeded(insert));
  bits = cast<Store>(*insert).getSource().getOwner<Bitcast>();
  select = bits.getInput().getOwner<Select>();
  group = select.getTrueValue().getOwner<vector::Shuffle>();
  EXPECT_EQ(group.getMask(), ArrayRef<int64_t>({0, 1, 2, 3, 8, 9, 10, 11}));
  EXPECT_EQ(select.getCondition().getType(),
            b.getVectorType({8}, b.getI1Type()));
}

TEST_F(X86VectorTest, SignMaskedTransfer) {
  auto load = lift({0xc4, 0x62, 0x01, 0x2c, 0x3a});
  ASSERT_TRUE(succeeded(load));
  auto bits = cast<Store>(*load).getSource().getOwner<Bitcast>();
  auto read = bits.getInput().getOwner<vector::MaskedLoad>();
  EXPECT_TRUE(read.getPassThru().getOwner<Constant>());
  EXPECT_TRUE(read.getMask().getOwner<SLt>());
  EXPECT_EQ(read.getMask().getType(), b.getVectorType({4}, b.getI1Type()));
  auto store = lift({0xc4, 0x62, 0xb5, 0x8e, 0x0a});
  ASSERT_TRUE(succeeded(store));
  auto write = cast<vector::MaskedStore>(*store);
  EXPECT_EQ(write.getValueToStore().getType(),
            b.getVectorType({4}, b.getI64Type()));

  auto implicit = lift({0x66, 0x0f, 0xf7, 0xc1});
  ASSERT_TRUE(succeeded(implicit));
  write = cast<vector::MaskedStore>(*implicit);
  auto address = write.getBase().getOwner<Deref>().getAddress();
  EXPECT_EQ(address.getOwner<Load>().getSource(), target->rdi);
  auto mask = write.getMask().getOwner<SLt>().getLhs();
  EXPECT_EQ(mask.getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
            target->xmm1);
  EXPECT_EQ(write.getValueToStore().getType(),
            b.getVectorType({16}, b.getI8Type()));
}

TEST_F(X86VectorTest, CacheHints) {
  auto read = lift({0x66, 0x0f, 0x38, 0x2a, 0x00});
  ASSERT_TRUE(succeeded(read));
  auto bits = cast<Store>(*read).getSource().getOwner<Bitcast>();
  auto load = bits.getInput().getOwner<Load>();
  EXPECT_TRUE(load->hasAttrOfType<x86::NonTemporalAttr>("x86.cache"));
  EXPECT_FALSE((*read)->hasAttr("x86.cache"));
  auto write = lift({0xf3, 0x0f, 0x2b, 0x00});
  ASSERT_TRUE(succeeded(write));
  EXPECT_TRUE((*write)->hasAttrOfType<x86::NonTemporalAttr>("x86.cache"));
  EXPECT_EQ(cast<Store>(*write).getSource().getType(), b.getI32Type());
  auto shared = lift({0x62, 0xe5, 0xff, 0xcf, 0x6f, 0x71, 0x7f});
  ASSERT_TRUE(succeeded(shared));
  bits = cast<Store>(*shared).getSource().getOwner<Bitcast>();
  auto masked = bits.getInput().getOwner<vector::MaskedLoad>();
  EXPECT_TRUE(masked->hasAttrOfType<x86::ReadSharedAttr>("x86.cache"));
}

TEST_F(X86VectorTest, PackSignedInputs) {
  auto root = lift({0x62, 0x01, 0x4d, 0x21, 0x6b, 0xe2});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<Select>();
  auto groups = merge.getTrueValue().getOwner<vector::Shuffle>();
  EXPECT_EQ(groups.getMask(), ArrayRef<int64_t>({0, 1, 2, 3, 8, 9, 10, 11, 4, 5,
                                                 6, 7, 12, 13, 14, 15}));
  EXPECT_EQ(merge.getCondition().getType(),
            b.getVectorType({16}, b.getI1Type()));
  auto bytes = lift({0x0f, 0x67, 0x00});
  ASSERT_TRUE(succeeded(bytes));
  bits = cast<Store>(*bytes).getSource().getOwner<Bitcast>();
  auto packed = bits.getInput().getOwner<vector::Shuffle>().getV1();
  auto upper = packed.getOwner<Trunc>().getInput().getOwner<Select>();
  EXPECT_EQ(upper.getTrueValue().getOwner<Constant>().getValue(),
            b.getI16IntegerAttr(255));
  auto lower = upper.getFalseValue().getOwner<Select>();
  EXPECT_TRUE(lower.getCondition().getOwner<SLt>());
  EXPECT_EQ(lower.getTrueValue().getOwner<Constant>().getValue(),
            b.getI16IntegerAttr(0));
}

TEST_F(X86VectorTest, BroadcastGroups) {
  auto root = lift({0x62, 0x62, 0x7d, 0x49, 0x5a, 0x31});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<Select>();
  auto repeat = merge.getTrueValue().getOwner<vector::Shuffle>();
  EXPECT_EQ(repeat.getV1(), repeat.getV2());
  EXPECT_EQ(repeat.getMask()->take_front(8),
            ArrayRef<int64_t>({0, 1, 2, 3, 0, 1, 2, 3}));
  auto load = repeat.getV1().getOwner<vector::MaskedLoad>();
  EXPECT_EQ(load.getMask().getType(), b.getVectorType({4}, b.getI1Type()));
  EXPECT_TRUE(load.getMask().getOwner<Or>());
  EXPECT_EQ(merge.getCondition().getType(),
            b.getVectorType({16}, b.getI1Type()));

  auto reg = lift({0x62, 0x02, 0x7d, 0x08, 0x59, 0xf4});
  ASSERT_TRUE(succeeded(reg));
  bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  repeat = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(repeat.getMask(), ArrayRef<int64_t>({0, 1, 0, 1}));
}

TEST_F(X86VectorTest, PermuteHalves) {
  auto root = lift({0xc4, 0x43, 0x2d, 0x06, 0xdc, 0x8b});
  ASSERT_TRUE(succeeded(root));
  auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  auto clear = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(clear.getMask(), ArrayRef<int64_t>({2, 2}));
  auto permute = clear.getV1().getOwner<vector::Shuffle>();
  EXPECT_EQ(permute.getMask(), ArrayRef<int64_t>({3, 0}));
}

TEST_F(X86VectorTest, ScalarMove) {
  auto reg = lift({0xf3, 0x0f, 0x10, 0xc1});
  ASSERT_TRUE(succeeded(reg));
  auto bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(
      merge.getV2().getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
      target->xmm0);
  auto mem = lift({0xf2, 0x0f, 0x10, 0x00});
  ASSERT_TRUE(succeeded(mem));
  bits = cast<Store>(*mem).getSource().getOwner<Bitcast>();
  merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_TRUE(merge.getV2().getOwner<Constant>());
  EXPECT_TRUE(merge.getV1().getOwner<Load>());
  EXPECT_EQ(merge.getMask()->size(), 2u);

  auto masked = lift({0x62, 0x71, 0x7e, 0x0a, 0x10, 0x3a});
  ASSERT_TRUE(succeeded(masked));
  bits = cast<Store>(*masked).getSource().getOwner<Bitcast>();
  merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_TRUE(merge.getV2().getOwner<Constant>());
  auto select = merge.getV1().getOwner<Select>();
  EXPECT_TRUE(select.getTrueValue().getOwner<vector::MaskedLoad>());

  auto store = lift({0x62, 0x45, 0x7e, 0x09, 0x11, 0x31});
  ASSERT_TRUE(succeeded(store));
  auto write = cast<vector::MaskedStore>(*store);
  EXPECT_EQ(write.getValueToStore().getType(),
            b.getVectorType({1}, b.getI16Type()));
}

TEST_F(X86VectorTest, ScalarArithmetic) {
  auto legacy = lift({0xf3, 0x0f, 0x58, 0xc1});
  ASSERT_TRUE(succeeded(legacy));
  auto bits = cast<Store>(*legacy).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<vector::Shuffle>();
  ASSERT_TRUE(merge);
  EXPECT_EQ(merge.getMask(), ArrayRef<int64_t>({0, 2, 3, 4}));
  auto add = merge.getV1().getOwner<Add>();
  ASSERT_TRUE(add);
  EXPECT_EQ(add.getType(), b.getVectorType({1}, b.getF32Type()));
  auto old = merge.getV2().getOwner<Bitcast>().getInput();
  EXPECT_EQ(old.getOwner<Load>().getSource(), target->xmm0);
  EXPECT_EQ(
      add.getLhs().getOwner<Bitcast>().getInput().getOwner<Trunc>().getInput(),
      old);

  auto vex = lift({0xc5, 0xf3, 0x51, 0xc2});
  ASSERT_TRUE(succeeded(vex));
  bits = cast<Store>(*vex).getSource().getOwner<Bitcast>();
  merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(merge.getMask(), ArrayRef<int64_t>({0, 2}));
  auto sqrt = merge.getV1().getOwner<Sqrt>();
  EXPECT_EQ(sqrt.getType(), b.getVectorType({1}, b.getF64Type()));
  EXPECT_EQ(
      merge.getV2().getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
      target->xmm1);
  EXPECT_EQ(sqrt.getInput()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Trunc>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->xmm2);
}

TEST_F(X86VectorTest, MaskedScalarArithmetic) {
  auto half = lift({0x62, 0x45, 0x16, 0x01, 0x58, 0x31});
  ASSERT_TRUE(succeeded(half));
  auto bits = cast<Store>(*half).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(merge.getMask()->size(), 8u);
  auto select = merge.getV1().getOwner<Select>();
  auto add = select.getTrueValue().getOwner<Add>();
  EXPECT_EQ(add.getType(), b.getVectorType({1}, b.getF16Type()));
  auto load = add.getRhs().getOwner<vector::MaskedLoad>();
  ASSERT_TRUE(load);
  EXPECT_EQ(load.getMask(), select.getCondition());
  EXPECT_EQ(load.getMask().getType(), b.getVectorType({1}, b.getI1Type()));
}

TEST_F(X86VectorTest, ScalarFusedOperands) {
  auto fma3 = lift({0x62, 0x52, 0x85, 0x0a, 0x99, 0xff});
  ASSERT_TRUE(succeeded(fma3));
  auto bits = cast<Store>(*fma3).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<vector::Shuffle>();
  auto mask = merge.getV1().getOwner<Select>();
  auto fused = mask.getTrueValue().getOwner<FMA>();
  EXPECT_EQ(fused.getType(), b.getVectorType({1}, b.getF64Type()));
  EXPECT_EQ(fused.getLhs(), mask.getFalseValue());
  EXPECT_EQ(merge.getV2().getOwner<Bitcast>().getInput(),
            fused.getLhs()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Trunc>()
                .getInput());

  auto fma4 = lift({0xc4, 0xe3, 0x79, 0x6a, 0x00, 0x00});
  ASSERT_TRUE(succeeded(fma4));
  bits = cast<Store>(*fma4).getSource().getOwner<Bitcast>();
  merge = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_TRUE(merge.getV2().getOwner<Constant>());
  fused = merge.getV1().getOwner<FMA>();
  EXPECT_EQ(fused.getType(), b.getVectorType({1}, b.getF32Type()));
  EXPECT_TRUE(fused.getRhs().getOwner<Load>());
}

TEST_F(X86VectorTest, FusedOperands) {
  auto input = [](Value value) {
    return value.getOwner<Bitcast>().getInput().getOwner<Load>().getSource();
  };
  auto check = [&](uint8_t opcode, Value x, Value y, Value z) {
    auto result = lift({0x62, 0x02, 0x1d, 0x13, opcode, 0xd9});
    ASSERT_TRUE(succeeded(result));
    auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
    auto select = bits.getInput().getOwner<Select>();
    ASSERT_TRUE(select);
    auto fused = select.getTrueValue().getOwner<FMA>();
    ASSERT_TRUE(fused);
    EXPECT_EQ(input(fused.getLhs()), x);
    EXPECT_EQ(input(fused.getRhs()), y);
    EXPECT_EQ(input(fused.getAddend()), z);
    EXPECT_EQ(input(select.getFalseValue()), target->zmm27);
    EXPECT_TRUE(
        llvm::is_contained(fused->getOperands(), select.getFalseValue()));
  };
  check(0x98, target->zmm27, target->zmm25, target->zmm28);
  check(0xa8, target->zmm28, target->zmm27, target->zmm25);
  check(0xb8, target->zmm28, target->zmm25, target->zmm27);
}

TEST_F(X86VectorTest, FusedSigns) {
  auto result = lift({0x62, 0x06, 0x15, 0x10, 0x9e, 0xf4});
  ASSERT_TRUE(succeeded(result));
  auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
  auto fused = bits.getInput().getOwner<FMA>();
  EXPECT_TRUE(fused.getLhs().getOwner<Bitcast>().getInput().getOwner<Xor>());
  EXPECT_TRUE(fused.getAddend().getOwner<Bitcast>().getInput().getOwner<Xor>());
  auto alternating = lift({0x62, 0x32, 0x35, 0x18, 0x96, 0xd4});
  ASSERT_TRUE(succeeded(alternating));
  bits = cast<Store>(*alternating).getSource().getOwner<Bitcast>();
  auto addend =
      bits.getInput().getOwner<FMA>().getAddend().getOwner<vector::Shuffle>();
  EXPECT_EQ(addend.getMask()->take_front(4), ArrayRef<int64_t>({16, 1, 18, 3}));
}

TEST_F(X86VectorTest, FloatingPointRounding) {
  auto dynamic = lift({0x62, 0xf1, 0x74, 0x49, 0x58, 0xc2});
  ASSERT_TRUE(succeeded(dynamic));
  auto bits = cast<Store>(*dynamic).getSource().getOwner<Bitcast>();
  auto add = bits.getInput().getOwner<Select>().getTrueValue().getOwner<Add>();
  ASSERT_TRUE(add);
  EXPECT_EQ(add.getType(), b.getVectorType({16}, b.getF32Type()));
  auto rounding = add.getRoundingMode().getOwner<Trunc>();
  auto field = rounding.getInput().getOwner<LShr>();
  EXPECT_EQ(field.getLhs().getOwner<Load>().getSource(), target->mxcsr);
  EXPECT_EQ(field.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(13));
  for (uint8_t mode = 0; mode < 4; ++mode) {
    uint8_t control = 0x18 | (mode << 5);
    auto embedded = lift({0x62, 0xf1, 0x74, control, 0x58, 0xc2});
    ASSERT_TRUE(succeeded(embedded));
    bits = cast<Store>(*embedded).getSource().getOwner<Bitcast>();
    auto sum = bits.getInput().getOwner<Add>();
    auto constant = sum.getRoundingMode().getOwner<Constant>();
    ASSERT_TRUE(constant);
    EXPECT_EQ(constant.getValue(), b.getIntegerAttr(b.getI2Type(), mode));
  }
  EXPECT_TRUE(target->mxcsr.hasOneUse());
}

TEST_F(X86VectorTest, FloatingPointWidths) {
  auto half = lift({0x62, 0x05, 0x14, 0x10, 0x58, 0xf4});
  ASSERT_TRUE(succeeded(half));
  auto bits = cast<Store>(*half).getSource().getOwner<Bitcast>();
  EXPECT_EQ(bits.getInput().getOwner<Add>().getType(),
            b.getVectorType({32}, b.getF16Type()));
  auto root = lift({0x62, 0x71, 0xfd, 0x18, 0x51, 0xcd});
  ASSERT_TRUE(succeeded(root));
  bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
  EXPECT_EQ(bits.getInput().getOwner<Sqrt>().getType(),
            b.getVectorType({8}, b.getF64Type()));
}

TEST_F(X86VectorTest, PackedAdd) {
  auto check = [&](ArrayRef<uint8_t> bytes, Value dest, Value lhs, Value rhs,
                   int64_t lanes) {
    SCOPED_TRACE(lanes);
    auto result = lift(bytes);
    ASSERT_TRUE(succeeded(result));
    auto store = cast<Store>(*result);
    EXPECT_EQ(store.getDestination(), dest);
    auto sum = store.getSource().getOwner<Bitcast>().getInput().getOwner<Add>();
    ASSERT_TRUE(sum);
    EXPECT_EQ(sum.getType(), b.getVectorType({lanes}, b.getI32Type()));
    EXPECT_FALSE(sum.getFlagsAttr());
    EXPECT_EQ(sum.getLhs()
                  .getOwner<Bitcast>()
                  .getInput()
                  .getOwner<Load>()
                  .getSource(),
              lhs);
    EXPECT_EQ(sum.getRhs()
                  .getOwner<Bitcast>()
                  .getInput()
                  .getOwner<Load>()
                  .getSource(),
              rhs);
  };
  check({0x0f, 0xfe, 0xc1}, target->mm0, target->mm0, target->mm1, 2);
  check({0x66, 0x0f, 0xfe, 0xc1}, target->xmm0, target->xmm0, target->xmm1, 4);
  check({0xc5, 0xf5, 0xfe, 0xc2}, target->ymm0, target->ymm1, target->ymm2, 8);
  check({0x62, 0xf1, 0x75, 0x48, 0xfe, 0xc2}, target->zmm0, target->zmm1,
        target->zmm2, 16);
}

TEST_F(X86VectorTest, Unpack) {
  auto packed = lift({0x62, 0x01, 0x2d, 0x40, 0x69, 0xf0});
  ASSERT_TRUE(succeeded(packed));
  auto bits = cast<Store>(*packed).getSource().getOwner<Bitcast>();
  auto shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(shuffle.getMask()->take_front(10),
            ArrayRef<int64_t>({4, 36, 5, 37, 6, 38, 7, 39, 12, 44}));

  auto mmx = lift({0x0f, 0x60, 0x00});
  ASSERT_TRUE(succeeded(mmx));
  bits = cast<Store>(*mmx).getSource().getOwner<Bitcast>();
  shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(shuffle.getV2().getType(), b.getVectorType({4}, b.getI8Type()));
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({0, 8, 1, 9, 2, 10, 3, 11}));
}

TEST_F(X86VectorTest, ShuffleBlocks) {
  auto result = lift({0x62, 0x53, 0xb5, 0x40, 0x23, 0xfb, 0x1b});
  ASSERT_TRUE(succeeded(result));
  auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
  auto shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({6, 7, 4, 5, 10, 11, 8, 9}));
}

TEST_F(X86VectorTest, Shuffle) {
  // Reverse the dwords within each 128-bit lane, even across a 512-bit source.
  auto packed = lift({0x62, 0x81, 0x7d, 0x48, 0x70, 0xd9, 0x1b});
  ASSERT_TRUE(succeeded(packed));
  auto bits = cast<Store>(*packed).getSource().getOwner<Bitcast>();
  auto shuffle = bits.getInput().getOwner<vector::Shuffle>();
  ASSERT_TRUE(shuffle);
  EXPECT_EQ(shuffle.getV1(), shuffle.getV2());
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({3, 2, 1, 0, 7, 6, 5, 4, 11,
                                                  10, 9, 8, 15, 14, 13, 12}));

  auto words = lift({0xf3, 0x0f, 0x70, 0xc1, 0x1b});
  ASSERT_TRUE(succeeded(words));
  bits = cast<Store>(*words).getSource().getOwner<Bitcast>();
  shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({0, 1, 2, 3, 7, 6, 5, 4}));

  auto pair = lift({0x62, 0x21, 0xbd, 0x48, 0xc6, 0xe6, 0x55});
  ASSERT_TRUE(succeeded(pair));
  bits = cast<Store>(*pair).getSource().getOwner<Bitcast>();
  shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_NE(shuffle.getV1(), shuffle.getV2());
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({1, 8, 3, 10, 5, 12, 7, 14}));
}

TEST_F(X86VectorTest, MaskAfterShuffle) {
  auto result = lift({0x62, 0xf1, 0x7d, 0x49, 0x70, 0x00, 0x1b});
  ASSERT_TRUE(succeeded(result));
  auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto shuffle = select.getTrueValue().getOwner<vector::Shuffle>();
  ASSERT_TRUE(shuffle);
  EXPECT_TRUE(shuffle.getV1().getOwner<Load>());
  EXPECT_EQ(shuffle.getV1(), shuffle.getV2());
}

TEST_F(X86VectorTest, BlendWithMask) {
  // vpblendmd zmm0{k1}, zmm1, zmm2
  auto result = lift({0x62, 0xf2, 0x75, 0x49, 0x64, 0xc2});
  ASSERT_TRUE(succeeded(result));
  auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  ASSERT_TRUE(select);
  EXPECT_EQ(select.getTrueValue()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->zmm2);
  EXPECT_EQ(select.getFalseValue()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->zmm1);
  EXPECT_TRUE(target->zmm0.hasOneUse());
}

TEST_F(X86VectorTest, Blend) {
  auto result = lift({0x66, 0x0f, 0x3a, 0x0c, 0xc1, 0x05});
  ASSERT_TRUE(succeeded(result));
  auto bits = cast<Store>(*result).getSource().getOwner<Bitcast>();
  auto shuffle = bits.getInput().getOwner<vector::Shuffle>();
  EXPECT_EQ(shuffle.getMask(), ArrayRef<int64_t>({4, 1, 6, 3}));
}

TEST_F(X86VectorTest, Broadcast) {
  auto reg = lift({0x62, 0x22, 0x7d, 0x48, 0x78, 0xcf});
  ASSERT_TRUE(succeeded(reg));
  auto bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  auto splat = bits.getInput().getOwner<vector::Broadcast>();
  EXPECT_EQ(splat.getType(), b.getVectorType({64}, b.getI8Type()));
  EXPECT_EQ(splat.getSource().getOwner<Trunc>().getType(), b.getI8Type());

  auto mask = lift({0x62, 0xf2, 0xfe, 0x48, 0x2a, 0xc1});
  ASSERT_TRUE(succeeded(mask));
  bits = cast<Store>(*mask).getSource().getOwner<Bitcast>();
  splat = bits.getInput().getOwner<vector::Broadcast>();
  auto extend = splat.getSource().getOwner<ZExt>();
  EXPECT_EQ(extend.getInput().getType(), b.getI8Type());
  EXPECT_EQ(extend.getType(), b.getI64Type());

  auto mem = lift({0x62, 0x62, 0x7d, 0x49, 0x58, 0x11});
  ASSERT_TRUE(succeeded(mem));
  bits = cast<Store>(*mem).getSource().getOwner<Bitcast>();
  splat = bits.getInput()
              .getOwner<Select>()
              .getTrueValue()
              .getOwner<vector::Broadcast>();
  ASSERT_TRUE(splat);
  EXPECT_EQ(splat.getSource().getType(), b.getVectorType({1}, b.getI32Type()));
  EXPECT_TRUE(splat.getSource().getOwner<vector::MaskedLoad>());
}

TEST_F(X86VectorTest, Widening) {
  // pmovsxbd xmm0, xmm1 consumes only four bytes of xmm1.
  auto packed = lift({0x66, 0x0f, 0x38, 0x21, 0xc1});
  ASSERT_TRUE(succeeded(packed));
  auto bits = cast<Store>(*packed).getSource().getOwner<Bitcast>();
  auto sign = bits.getInput().getOwner<SExt>();
  EXPECT_EQ(sign.getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_EQ(sign.getInput().getType(), b.getVectorType({4}, b.getI8Type()));
  EXPECT_EQ(sign.getInput().getOwner<Bitcast>().getInput().getType(),
            b.getI32Type());

  auto masked = lift({0x62, 0x62, 0x7d, 0x49, 0x30, 0x01});
  ASSERT_TRUE(succeeded(masked));
  bits = cast<Store>(*masked).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto zero = select.getTrueValue().getOwner<ZExt>();
  auto load = zero.getInput().getOwner<vector::MaskedLoad>();
  ASSERT_TRUE(load);
  EXPECT_EQ(load.getMask(), select.getCondition());
  EXPECT_EQ(load.getType(), b.getVectorType({32}, b.getI8Type()));
  EXPECT_EQ(zero.getType(), b.getVectorType({32}, b.getI16Type()));
}

TEST_F(X86VectorTest, SaturatingArithmetic) {
  auto add = lift({0x62, 0x01, 0x65, 0x40, 0xec, 0xe1});
  ASSERT_TRUE(succeeded(add));
  auto bits = cast<Store>(*add).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto limit = select.getTrueValue().getOwner<Select>();
  EXPECT_EQ(
      cast<IntegerAttr>(limit.getTrueValue().getOwner<Constant>().getValue())
          .getInt(),
      -128);
  EXPECT_EQ(
      cast<IntegerAttr>(limit.getFalseValue().getOwner<Constant>().getValue())
          .getInt(),
      127);
  EXPECT_TRUE(select.getFalseValue().getOwner<Add>());

  auto sub = lift({0x62, 0x21, 0x75, 0x40, 0xd9, 0xcf});
  ASSERT_TRUE(succeeded(sub));
  bits = cast<Store>(*sub).getSource().getOwner<Bitcast>();
  select = bits.getInput().getOwner<Select>();
  auto difference = select.getFalseValue().getOwner<Sub>();
  auto borrow = select.getCondition().getOwner<ULt>();
  EXPECT_EQ(borrow.getLhs(), difference.getLhs());
  EXPECT_EQ(borrow.getRhs(), difference.getRhs());
  EXPECT_EQ(select.getTrueValue().getOwner<Constant>().getValue(),
            b.getI16IntegerAttr(0));
}

TEST_F(X86VectorTest, MultiplyAdd52) {
  for (uint8_t opcode : {0xb4, 0xb5}) {
    auto root = lift({0x62, 2, 0x95, 0, opcode, 0xf4});
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto add = bits.getInput().getOwner<Add>();
    EXPECT_EQ(add.getType(), b.getVectorType({2}, b.getI64Type()));
    auto half = add.getRhs().getOwner<ZExt>().getInput().getOwner<Trunc>();
    EXPECT_EQ(half.getType(), b.getVectorType({2}, b.getIntegerType(52)));
    Value product = half.getInput();
    if (opcode == 0xb5) {
      auto shift = product.getOwner<LShr>();
      EXPECT_EQ(shift.getRhs().getOwner<Constant>().getValue(),
                b.getIntegerAttr(b.getIntegerType(104), 52));
      product = shift.getLhs();
    }
    ASSERT_TRUE(product.getOwner<Mul>());
    EXPECT_EQ(product.getType(), b.getVectorType({2}, b.getIntegerType(104)));
  }
}

TEST_F(X86VectorTest, DotProduct) {
  auto bytes = lift({0x62, 0xa2, 0x4d, 0, 0x50, 0xef});
  ASSERT_TRUE(succeeded(bytes));
  auto bits = cast<Store>(*bytes).getSource().getOwner<Bitcast>();
  auto acc = bits.getInput().getOwner<Add>();
  ASSERT_TRUE(acc);
  EXPECT_EQ(acc.getType(), b.getVectorType({4}, b.getI32Type()));
  auto pairs =
      acc.getRhs().getOwner<Add>().getLhs().getOwner<vector::Shuffle>();
  auto group = pairs.getV1().getOwner<Add>();
  auto products =
      group.getLhs().getOwner<vector::Shuffle>().getV1().getOwner<Mul>();
  EXPECT_TRUE(products.getLhs().getOwner<ZExt>());
  EXPECT_TRUE(products.getRhs().getOwner<SExt>());
  EXPECT_EQ(products.getType(), b.getVectorType({16}, b.getI32Type()));

  auto words = lift({0x62, 0x82, 0x45, 0, 0xd3, 0xf0});
  ASSERT_TRUE(succeeded(words));
  bits = cast<Store>(*words).getSource().getOwner<Bitcast>();
  auto clamp = bits.getInput().getOwner<Trunc>().getInput().getOwner<Select>();
  EXPECT_TRUE(clamp.getCondition().getOwner<SLt>());
  EXPECT_EQ(clamp.getType(), b.getVectorType({4}, b.getI64Type()));
  EXPECT_EQ(clamp.getTrueValue().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(INT32_MAX));

  auto bothUnsigned = lift({0x62, 0x82, 0x44, 1, 0xd3, 0xf0});
  ASSERT_TRUE(succeeded(bothUnsigned));
  bits = cast<Store>(*bothUnsigned).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<Select>();
  ASSERT_TRUE(merge);
  clamp = merge.getTrueValue().getOwner<Trunc>().getInput().getOwner<Select>();
  EXPECT_TRUE(clamp.getCondition().getOwner<ULt>());
  EXPECT_EQ(clamp.getTrueValue().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(UINT32_MAX));
  EXPECT_EQ(clamp.getFalseValue()
                .getOwner<Add>()
                .getLhs()
                .getOwner<ZExt>()
                .getInput(),
            merge.getFalseValue());
}

TEST_F(X86VectorTest, RegisterPermute) {
  auto check = [&](ArrayRef<uint8_t> bytes, Type type, IntegerAttr mask) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto shuffle = bits.getInput().getOwner<vector::Shuffle>();
    ASSERT_TRUE(shuffle && shuffle.getIndices());
    EXPECT_EQ(shuffle.getType(), type);
    EXPECT_EQ(shuffle.getV1(), shuffle.getV2());
    auto index = shuffle.getIndices().getOwner<And>();
    EXPECT_EQ(index.getRhs().getOwner<Constant>().getValue(), mask);
  };
  check({0x62, 0x42, 0x2d, 0x48, 0x36, 0xc8},
        b.getVectorType({16}, b.getI32Type()), b.getI32IntegerAttr(15));
  check({0x62, 0xa2, 0xc5, 0x40, 0x36, 0xee},
        b.getVectorType({8}, b.getI64Type()), b.getI64IntegerAttr(7));
}

TEST_F(X86VectorTest, TwoTablePermute) {
  for (uint8_t opcode : {0x76, 0x7e}) {
    auto root = lift({0x62, 0x52, 0x65, 0x49, opcode, 0xc9});
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto merge = bits.getInput().getOwner<Select>();
    ASSERT_TRUE(merge);
    auto shuffle = merge.getTrueValue().getOwner<vector::Shuffle>();
    ASSERT_TRUE(shuffle);
    auto index = shuffle.getIndices().getOwner<And>();
    EXPECT_EQ(index.getRhs().getOwner<Constant>().getValue(),
              b.getI32IntegerAttr(31));
    EXPECT_EQ(merge.getFalseValue(),
              opcode == 0x76 ? index.getLhs() : shuffle.getV1());
    EXPECT_NE(shuffle.getV1(), shuffle.getV2());
  }
}

TEST_F(X86VectorTest, LaneShuffle) {
  auto mmx = lift({0x0f, 0x38, 0, 0xdb});
  ASSERT_TRUE(succeeded(mmx));
  auto bits = cast<Store>(*mmx).getSource().getOwner<Bitcast>();
  auto clear = bits.getInput().getOwner<Select>();
  ASSERT_TRUE(clear);
  auto shuffle = clear.getFalseValue().getOwner<vector::Shuffle>();
  auto index = shuffle.getIndices().getOwner<And>();
  EXPECT_EQ(index.getLhs(), clear.getCondition().getOwner<SLt>().getLhs());
  EXPECT_EQ(index.getRhs().getOwner<Constant>().getValue(),
            b.getI8IntegerAttr(7));

  auto pd = lift({0x62, 2, 0xad, 0x20, 0x0d, 0xd0});
  ASSERT_TRUE(succeeded(pd));
  bits = cast<Store>(*pd).getSource().getOwner<Bitcast>();
  shuffle = bits.getInput().getOwner<vector::Shuffle>();
  auto absolute = shuffle.getIndices().getOwner<Or>();
  ASSERT_TRUE(absolute);
  auto base = absolute.getLhs().getOwner<And>();
  EXPECT_TRUE(base.getLhs().getOwner<vector::Step>());
  EXPECT_EQ(base.getRhs().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(-2));
  EXPECT_TRUE(absolute.getRhs().getOwner<And>().getLhs().getOwner<LShr>());
}

TEST_F(X86VectorTest, FloatPredicates) {
  auto legacy = lift({0x0f, 0xc2, 0xc8, 0x09});
  ASSERT_TRUE(succeeded(legacy));
  auto bits = cast<Store>(*legacy).getSource().getOwner<Bitcast>();
  auto ones = bits.getInput().getOwner<Bitcast>().getInput().getOwner<SExt>();
  EXPECT_EQ(ones.getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_TRUE(ones.getInput().getOwner<Lt>());

  for (uint8_t imm = 0; imm < 32; ++imm) {
    auto root = lift({0x62, 0x91, 0x14, 0, 0xc2, 0xe4, imm});
    ASSERT_TRUE(succeeded(root)) << unsigned(imm);
    auto dest = cast<Store>(*root);
    EXPECT_EQ(dest.getDestination(), target->k4);
    auto packed =
        dest.getSource().getOwner<ZExt>().getInput().getOwner<Bitcast>();
    EXPECT_EQ(packed.getInput().getType(), b.getVectorType({4}, b.getI1Type()));
    if ((imm & 15) == 3) {
      auto ordered = packed.getInput().getOwner<Xor>().getLhs().getOwner<And>();
      auto lhs = ordered.getLhs().getOwner<Eq>();
      auto rhs = ordered.getRhs().getOwner<Eq>();
      EXPECT_EQ(lhs.getLhs(), lhs.getRhs());
      EXPECT_EQ(rhs.getLhs(), rhs.getRhs());
      EXPECT_NE(lhs.getLhs(), rhs.getLhs());
    }
  }

  auto scalar = lift({0x62, 0x93, 0x16, 1, 0xc2, 0xec, 0x1a});
  ASSERT_TRUE(succeeded(scalar));
  bits = cast<Store>(*scalar)
             .getSource()
             .getOwner<ZExt>()
             .getInput()
             .getOwner<Bitcast>();
  auto masked = bits.getInput().getOwner<And>();
  ASSERT_TRUE(masked);
  EXPECT_EQ(masked.getType(), b.getVectorType({1}, b.getI1Type()));
}

TEST_F(X86VectorTest, FloatMinMax) {
  auto check = [&](ArrayRef<uint8_t> bytes, Type type, bool maximum,
                   bool scalar) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    Value result =
        cast<Store>(*root).getSource().getOwner<Bitcast>().getInput();
    if (scalar)
      result = result.getOwner<vector::Shuffle>().getV1();
    auto choose = result.getOwner<Select>();
    ASSERT_TRUE(choose);
    EXPECT_EQ(choose.getType(), type);
    auto lt = choose.getCondition().getOwner<Lt>();
    ASSERT_TRUE(lt);
    EXPECT_EQ(choose.getTrueValue(), maximum ? lt.getRhs() : lt.getLhs());
    EXPECT_EQ(choose.getFalseValue(), maximum ? lt.getLhs() : lt.getRhs());
  };
  check({0x0f, 0x5d, 0xcb}, b.getVectorType({4}, b.getF32Type()), false, false);
  check({0xf2, 0x0f, 0x5f, 0xcb}, b.getVectorType({1}, b.getF64Type()), true,
        true);
  check({0x62, 5, 0x16, 0, 0x5d, 0xf4}, b.getVectorType({1}, b.getF16Type()),
        false, true);
  check({0x62, 0x21, 0x4c, 0x18, 0x5f, 0xcc},
        b.getVectorType({16}, b.getF32Type()), true, false);
}

TEST_F(X86VectorTest, MinMax) {
  auto min = lift({0x62, 0x92, 0x7d, 0x40, 0x39, 0xd0});
  ASSERT_TRUE(succeeded(min));
  auto bits = cast<Store>(*min).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  auto less = select.getCondition().getOwner<SLt>();
  ASSERT_TRUE(less);
  EXPECT_EQ(select.getTrueValue(), less.getLhs());
  EXPECT_EQ(select.getFalseValue(), less.getRhs());
  EXPECT_EQ(select.getType(), b.getVectorType({16}, b.getI32Type()));

  auto max = lift({0x62, 0x01, 0x6d, 0x40, 0xde, 0xe9});
  ASSERT_TRUE(succeeded(max));
  bits = cast<Store>(*max).getSource().getOwner<Bitcast>();
  select = bits.getInput().getOwner<Select>();
  auto below = select.getCondition().getOwner<ULt>();
  ASSERT_TRUE(below);
  EXPECT_EQ(select.getTrueValue(), below.getRhs());
  EXPECT_EQ(select.getFalseValue(), below.getLhs());
  EXPECT_EQ(select.getType(), b.getVectorType({64}, b.getI8Type()));
}

TEST_F(X86VectorTest, AbsoluteValue) {
  auto abs = lift({0x62, 0x92, 0xfd, 0x48, 0x1f, 0xe8});
  ASSERT_TRUE(succeeded(abs));
  auto bits = cast<Store>(*abs).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  EXPECT_EQ(select.getType(), b.getVectorType({8}, b.getI64Type()));
  EXPECT_EQ(select.getTrueValue().getOwner<Sub>().getRhs(),
            select.getFalseValue());
}

TEST_F(X86VectorTest, ScalarToInteger) {
  auto legacy = lift({0xf3, 0x0f, 0x2c, 0});
  ASSERT_TRUE(succeeded(legacy));
  auto cvt = cast<Store>(*legacy).getSource().getOwner<FPToSI>();
  ASSERT_TRUE(cvt);
  EXPECT_EQ(cvt.getType(), b.getI32Type());
  EXPECT_EQ(cvt.getInput().getType(), b.getF32Type());
  EXPECT_FALSE(cvt.getRoundingMode());

  auto rounded = lift({0x62, 0x11, 0xff, 0x18, 0x2d, 0xc3});
  ASSERT_TRUE(succeeded(rounded));
  cvt = cast<Store>(*rounded).getSource().getOwner<FPToSI>();
  EXPECT_EQ(cvt.getType(), b.getI64Type());
  EXPECT_EQ(cvt.getInput().getType(), b.getF64Type());
  EXPECT_EQ(cvt.getRoundingMode().getOwner<Constant>().getValue(),
            b.getIntegerAttr(b.getI2Type(), 0));

  auto truncate = lift({0x62, 0x11, 0xfe, 8, 0x78, 0xc3});
  ASSERT_TRUE(succeeded(truncate));
  auto unsignedInt = cast<Store>(*truncate).getSource().getOwner<FPToUI>();
  ASSERT_TRUE(unsignedInt);
  EXPECT_FALSE(unsignedInt.getRoundingMode());
}

TEST_F(X86VectorTest, IntegerToScalar) {
  auto check = [&](ArrayRef<uint8_t> bytes, Type from, Type to, Value upper) {
    auto root = lift(bytes);
    ASSERT_TRUE(succeeded(root));
    auto bits = cast<Store>(*root).getSource().getOwner<Bitcast>();
    auto merge = bits.getInput().getOwner<vector::Shuffle>();
    ASSERT_TRUE(merge);
    EXPECT_EQ(merge.getV2()
                  .getOwner<Bitcast>()
                  .getInput()
                  .getOwner<Load>()
                  .getSource(),
              upper);
    auto cvt = merge.getV1().getOwner<Bitcast>().getInput().getOwner<SIToFP>();
    ASSERT_TRUE(cvt);
    EXPECT_EQ(cvt.getInput().getType(), from);
    EXPECT_EQ(cvt.getType(), to);
  };
  check({0xf2, 0x0f, 0x2a, 0xe9}, b.getI32Type(), b.getF64Type(), target->xmm5);
  check({0x62, 0x45, 0x96, 0, 0x2a, 0xf4}, b.getI64Type(), b.getF16Type(),
        target->xmm29);
  check({0xf3, 0x0f, 0x2a, 0x00}, b.getI32Type(), b.getF32Type(), target->xmm0);
}

TEST_F(X86VectorTest, ScalarFloatConversion) {
  auto narrow = lift({0xf2, 0x0f, 0x5a, 0x00});
  ASSERT_TRUE(succeeded(narrow));
  auto bits = cast<Store>(*narrow).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<vector::Shuffle>();
  auto cvt = merge.getV1().getOwner<TruncF>();
  ASSERT_TRUE(cvt);
  EXPECT_EQ(cvt.getInput().getType(), b.getVectorType({1}, b.getF64Type()));
  EXPECT_EQ(cvt.getType(), b.getVectorType({1}, b.getF32Type()));
  EXPECT_EQ(merge.getMask(), ArrayRef<int64_t>({0, 2, 3, 4}));

  auto wide = lift({0x62, 0x51, 0x06, 0x0a, 0x5a, 0xff});
  ASSERT_TRUE(succeeded(wide));
  bits = cast<Store>(*wide).getSource().getOwner<Bitcast>();
  merge = bits.getInput().getOwner<vector::Shuffle>();
  auto masked = merge.getV1().getOwner<Select>();
  ASSERT_TRUE(masked);
  EXPECT_TRUE(masked.getTrueValue().getOwner<ExtF>());
  EXPECT_EQ(masked.getType(), b.getVectorType({1}, b.getF64Type()));
}

TEST_F(X86VectorTest, PackedIntegerConversion) {
  auto legacy = lift({0x0f, 0x5b, 0x00});
  ASSERT_TRUE(succeeded(legacy));
  auto bits = cast<Store>(*legacy).getSource().getOwner<Bitcast>();
  auto cvt = bits.getInput().getOwner<SIToFP>();
  ASSERT_TRUE(cvt);
  EXPECT_EQ(cvt.getInput().getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_EQ(cvt.getType(), b.getVectorType({4}, b.getF32Type()));
  EXPECT_TRUE(cvt.getRoundingMode().getOwner<Trunc>());

  auto exact = lift({0x62, 0x21, 0x7e, 0x28, 0xe6, 0xe7});
  ASSERT_TRUE(succeeded(exact));
  bits = cast<Store>(*exact).getSource().getOwner<Bitcast>();
  cvt = bits.getInput().getOwner<SIToFP>();
  EXPECT_EQ(cvt.getInput().getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_EQ(cvt.getType(), b.getVectorType({4}, b.getF64Type()));
  EXPECT_FALSE(cvt.getRoundingMode());

  auto truncate = lift({0x62, 0x01, 0x7e, 0x28, 0x5b, 0xcc});
  ASSERT_TRUE(succeeded(truncate));
  bits = cast<Store>(*truncate).getSource().getOwner<Bitcast>();
  auto signedInt = bits.getInput().getOwner<FPToSI>();
  ASSERT_TRUE(signedInt);
  EXPECT_FALSE(signedInt.getRoundingMode());
  EXPECT_EQ(signedInt.getType(), b.getVectorType({8}, b.getI32Type()));

  auto convert = lift({0x62, 0x81, 0xfd, 0x28, 0x79, 0xe8});
  ASSERT_TRUE(succeeded(convert));
  bits = cast<Store>(*convert).getSource().getOwner<Bitcast>();
  auto unsignedInt = bits.getInput().getOwner<FPToUI>();
  ASSERT_TRUE(unsignedInt);
  EXPECT_TRUE(unsignedInt.getRoundingMode());
  EXPECT_EQ(unsignedInt.getType(), b.getVectorType({4}, b.getI64Type()));
}

TEST_F(X86VectorTest, PackedFloatingConversion) {
  auto wide = lift({0xc4, 0xe2, 0x79, 0x13, 0});
  ASSERT_TRUE(succeeded(wide));
  auto bits = cast<Store>(*wide).getSource().getOwner<Bitcast>();
  auto extend = bits.getInput().getOwner<ExtF>();
  ASSERT_TRUE(extend);
  EXPECT_EQ(extend.getInput().getType(), b.getVectorType({4}, b.getF16Type()));
  EXPECT_TRUE(extend.getInput().getOwner<Load>());
  EXPECT_EQ(extend.getType(), b.getVectorType({4}, b.getF32Type()));

  auto narrow = lift({0x62, 0x23, 0x7d, 8, 0x1d, 0xcd, 0x7b});
  ASSERT_TRUE(succeeded(narrow));
  auto zero = cast<Store>(*narrow).getSource().getOwner<ZExt>();
  ASSERT_TRUE(zero);
  auto trunc =
      zero.getInput().getOwner<Bitcast>().getInput().getOwner<TruncF>();
  ASSERT_TRUE(trunc);
  EXPECT_EQ(trunc.getType(), b.getVectorType({4}, b.getF16Type()));
  EXPECT_EQ(trunc.getRoundingMode().getOwner<Constant>().getValue(),
            b.getIntegerAttr(b.getI2Type(), 3));

  auto masked = lift({0x62, 0xf3, 0x7d, 0x49, 0x1d, 0x31, 0xab});
  ASSERT_TRUE(succeeded(masked));
  auto store = cast<vector::MaskedStore>(*masked);
  EXPECT_EQ(store.getMask().getType(), b.getVectorType({16}, b.getI1Type()));
  EXPECT_EQ(getElementTypeOrSelf(store.getBase().getType()),
            b.getVectorType({16}, b.getF16Type()));
}

TEST_F(X86VectorTest, BroadcastConversion) {
  auto cvt = lift({0x62, 0xf1, 0x7c, 0x59, 0x5a, 0x18});
  ASSERT_TRUE(succeeded(cvt));
  auto bits = cast<Store>(*cvt).getSource().getOwner<Bitcast>();
  auto merge = bits.getInput().getOwner<Select>();
  ASSERT_TRUE(merge);
  auto extend = merge.getTrueValue().getOwner<ExtF>();
  EXPECT_EQ(extend.getType(), b.getVectorType({8}, b.getF64Type()));
  auto broadcast = extend.getInput().getOwner<vector::Broadcast>();
  ASSERT_TRUE(broadcast);
  auto load = broadcast.getSource().getOwner<vector::MaskedLoad>();
  ASSERT_TRUE(load);
  EXPECT_EQ(load.getType(), b.getVectorType({1}, b.getF32Type()));
}

TEST_F(X86VectorTest, MMXConversion) {
  auto cvt = lift({0x0f, 0x2a, 0xcc});
  ASSERT_TRUE(succeeded(cvt));
  auto store = cast<Store>(*cvt);
  auto merge = store.getSource()
                   .getOwner<Bitcast>()
                   .getInput()
                   .getOwner<vector::Shuffle>();
  ASSERT_TRUE(merge);
  EXPECT_EQ(merge.getMask(), ArrayRef<int64_t>({0, 1, 4, 5}));
  EXPECT_TRUE(merge.getV1().getOwner<SIToFP>());
  EXPECT_EQ(
      merge.getV2().getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
      store.getDestination());
  auto reverse = lift({0x66, 0x0f, 0x2d, 0xdd});
  ASSERT_TRUE(succeeded(reverse));
  auto bits = cast<Store>(*reverse).getSource().getOwner<Bitcast>();
  EXPECT_EQ(bits.getInput().getType(), b.getVectorType({2}, b.getI32Type()));
}

TEST_F(X86VectorTest, BitCounts) {
  auto pop = lift({0x62, 0xa2, 0x7d, 8, 0x54, 0xef});
  ASSERT_TRUE(succeeded(pop));
  auto bits = cast<Store>(*pop).getSource().getOwner<Bitcast>();
  auto count = bits.getInput().getOwner<CtPop>();
  ASSERT_TRUE(count);
  EXPECT_EQ(count.getType(), b.getVectorType({16}, b.getI8Type()));
  EXPECT_FALSE(count.getFlagsAttr());

  auto clz = lift({0x62, 2, 0x7d, 8, 0x44, 0xd2});
  ASSERT_TRUE(succeeded(clz));
  bits = cast<Store>(*clz).getSource().getOwner<Bitcast>();
  auto leading = bits.getInput().getOwner<CountLeadingZeros>();
  ASSERT_TRUE(leading);
  EXPECT_EQ(leading.getType(), b.getVectorType({4}, b.getI32Type()));
  EXPECT_FALSE(leading.getFlagsAttr());
}

TEST_F(X86VectorTest, Rotate) {
  auto imm = lift({0x62, 0x91, 0x65, 0x40, 0x72, 0xcb, 0x7b});
  ASSERT_TRUE(succeeded(imm));
  auto bits = cast<Store>(*imm).getSource().getOwner<Bitcast>();
  auto rotate = bits.getInput().getOwner<Or>();
  auto left = rotate.getLhs().getOwner<Shl>();
  auto right = rotate.getRhs().getOwner<LShr>();
  EXPECT_EQ(left.getLhs(), right.getLhs());
  EXPECT_EQ(left.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(27));
  EXPECT_EQ(right.getRhs().getOwner<Sub>().getRhs(), left.getRhs());

  auto reg = lift({0x62, 0x02, 0xd5, 0, 0x14, 0xd0});
  ASSERT_TRUE(succeeded(reg));
  bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  rotate = bits.getInput().getOwner<Or>();
  auto count = rotate.getRhs().getOwner<LShr>().getRhs().getOwner<And>();
  EXPECT_EQ(count.getRhs().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(63));
}

TEST_F(X86VectorTest, FunnelShift) {
  auto imm = lift({0x62, 0xa3, 0xc5, 0, 0x70, 0xef, 0x10});
  ASSERT_TRUE(succeeded(imm));
  auto bits = cast<Store>(*imm).getSource().getOwner<Bitcast>();
  auto shift = bits.getInput().getOwner<Or>();
  auto left = shift.getLhs().getOwner<Shl>();
  auto right = shift.getRhs().getOwner<LShr>();
  EXPECT_NE(left.getLhs(), right.getLhs());
  EXPECT_EQ(left.getRhs().getOwner<Constant>().getValue(),
            b.getI16IntegerAttr(0));
  EXPECT_EQ(
      right.getRhs().getOwner<Sub>().getLhs().getOwner<Constant>().getValue(),
      b.getI16IntegerAttr(16));

  auto reg = lift({0x62, 0xa2, 0xc5, 0, 0x72, 0xef});
  ASSERT_TRUE(succeeded(reg));
  bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  shift = bits.getInput().getOwner<Or>();
  auto count = shift.getRhs().getOwner<LShr>().getRhs().getOwner<And>();
  EXPECT_EQ(count.getRhs().getOwner<Constant>().getValue(),
            b.getI16IntegerAttr(15));
}

TEST_F(X86VectorTest, ShiftCounts) {
  auto imm = lift({0x62, 0x91, 0x15, 0x40, 0x72, 0xf0, 0x7b});
  ASSERT_TRUE(succeeded(imm));
  auto bits = cast<Store>(*imm).getSource().getOwner<Bitcast>();
  auto shift = bits.getInput().getOwner<Shl>();
  EXPECT_EQ(shift.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(123));
  EXPECT_EQ(shift.getType(), b.getVectorType({16}, b.getI32Type()));

  auto reg = lift({0x62, 0x21, 0x1d, 0x48, 0xe2, 0xc9});
  ASSERT_TRUE(succeeded(reg));
  bits = cast<Store>(*reg).getSource().getOwner<Bitcast>();
  auto count =
      bits.getInput().getOwner<AShr>().getRhs().getOwner<vector::Broadcast>();
  ASSERT_TRUE(count);
  auto clamp =
      count.getSource().getOwner<Trunc>().getInput().getOwner<Select>();
  EXPECT_EQ(clamp.getTrueValue().getType(), b.getI64Type());
  EXPECT_EQ(clamp.getFalseValue().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(32));

  auto variable = lift({0x62, 0x82, 0xd5, 0x48, 0x47, 0xc2});
  ASSERT_TRUE(succeeded(variable));
  bits = cast<Store>(*variable).getSource().getOwner<Bitcast>();
  shift = bits.getInput().getOwner<Shl>();
  EXPECT_TRUE(shift.getRhs().getOwner<Bitcast>());
  EXPECT_EQ(shift.getRhs().getType(), b.getVectorType({8}, b.getI64Type()));

  auto mask = lift({0xc4, 0xe3, 0xf9, 0x30, 0xc9, 0x01});
  ASSERT_TRUE(succeeded(mask));
  auto value = cast<Store>(*mask).getSource().getOwner<ZExt>().getInput();
  EXPECT_EQ(value.getOwner<LShr>().getType(), b.getI16Type());
}

TEST_F(X86VectorTest, MaskArithmetic) {
  auto add = lift({0xc5, 0xcc, 0x4a, 0xd6});
  ASSERT_TRUE(succeeded(add));
  auto store = cast<Store>(*add);
  EXPECT_EQ(store.getDestination(), target->k2);
  auto sum = store.getSource().getOwner<ZExt>().getInput().getOwner<Add>();
  EXPECT_EQ(sum.getType(), b.getI16Type());
  EXPECT_FALSE(sum.getFlagsAttr());
  EXPECT_EQ(
      sum.getLhs().getOwner<Trunc>().getInput().getOwner<Load>().getSource(),
      target->k6);
  auto full = lift({0xc4, 0xe1, 0xd4, 0x41, 0xef});
  ASSERT_TRUE(succeeded(full));
  auto bits = cast<Store>(*full).getSource().getOwner<And>();
  ASSERT_TRUE(bits);
  EXPECT_EQ(bits.getType(), b.getI64Type());
  EXPECT_TRUE(bits.getRhs().getOwner<Load>());
}

TEST_F(X86VectorTest, MaskMove) {
  auto reg = lift({0xc5, 0x79, 0x93, 0xeb});
  ASSERT_TRUE(succeeded(reg));
  auto store = cast<Store>(*reg);
  EXPECT_EQ(store.getDestination(), target->r13d);
  auto extend = store.getSource().getOwner<ZExt>();
  EXPECT_EQ(extend.getInput().getType(), b.getI8Type());
  EXPECT_EQ(extend.getType(), b.getI32Type());

  auto mem = lift({0xc4, 0xe1, 0xf9, 0x91, 0x19});
  ASSERT_TRUE(succeeded(mem));
  store = cast<Store>(*mem);
  EXPECT_EQ(store.getDestination().getType(), RefType::get(b.getI32Type()));
  EXPECT_EQ(store.getSource()
                .getOwner<Trunc>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->k3);
}

TEST_F(X86VectorTest, PackedComparison) {
  auto packed = lift({0x66, 0x0f, 0x76, 0xc1});
  ASSERT_TRUE(succeeded(packed));
  auto bits = cast<Store>(*packed).getSource().getOwner<Bitcast>();
  auto select = bits.getInput().getOwner<Select>();
  ASSERT_TRUE(select);
  EXPECT_EQ(select.getCondition().getType(),
            b.getVectorType({4}, b.getI1Type()));
  EXPECT_TRUE(
      cast<IntegerAttr>(select.getTrueValue().getOwner<Constant>().getValue())
          .getValue()
          .isAllOnes());

  // vpcmpeqd k5{k4}, zmm8, zmm21
  auto masked = lift({0x62, 0xb1, 0x3d, 0x4c, 0x76, 0xed});
  ASSERT_TRUE(succeeded(masked));
  auto store = cast<Store>(*masked);
  EXPECT_EQ(store.getDestination(), target->k5);
  auto extend = store.getSource().getOwner<ZExt>();
  auto active =
      extend.getInput().getOwner<Bitcast>().getInput().getOwner<And>();
  ASSERT_TRUE(active);
  EXPECT_TRUE(active.getLhs().getOwner<Eq>());
  EXPECT_EQ(active.getRhs()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Trunc>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->k4);
}

TEST_F(X86VectorTest, CompareImmediate) {
  for (uint8_t predicate = 0; predicate < 8; ++predicate) {
    auto result = lift({0x62, 0xf3, 0x75, 0x48, 0x1e, 0xc2, predicate});
    ASSERT_TRUE(succeeded(result));
    auto dest = cast<Store>(*result);
    EXPECT_EQ(dest.getDestination(), target->k0);
    auto bits = dest.getSource().getOwner<ZExt>().getInput();
    EXPECT_EQ(bits.getType(), b.getI16Type());
    if (predicate == 1)
      EXPECT_TRUE(bits.getOwner<Bitcast>().getInput().getOwner<ULt>());
  }
}

TEST_F(X86VectorTest, MaskedXor) {
  auto result = lift({0x62, 0xf1, 0x75, 0x49, 0xef, 0xc2});
  ASSERT_TRUE(succeeded(result));
  auto value = cast<Store>(*result).getSource().getOwner<Bitcast>().getInput();
  auto op = value.getOwner<Select>().getTrueValue().getOwner<Xor>();
  ASSERT_TRUE(op);
  EXPECT_EQ(op.getType(), b.getVectorType({16}, b.getI32Type()));
  EXPECT_FALSE(op.getFlagsAttr());
}

TEST_F(X86VectorTest, MergeAndZero) {
  for (uint8_t control : {0x49, 0xc9}) {
    auto result = lift({0x62, 0xf1, 0x75, control, 0xfe, 0xc2});
    ASSERT_TRUE(succeeded(result));
    auto store = cast<Store>(*result);
    auto select =
        store.getSource().getOwner<Bitcast>().getInput().getOwner<Select>();
    ASSERT_TRUE(select);
    EXPECT_TRUE(select.getTrueValue().getOwner<Add>());
    auto mask = select.getCondition().getOwner<Bitcast>();
    EXPECT_EQ(mask.getType(), b.getVectorType({16}, b.getI1Type()));
    auto low = mask.getInput().getOwner<Trunc>();
    EXPECT_EQ(low.getType(), b.getI16Type());
    EXPECT_EQ(low.getInput().getOwner<Load>().getSource(), target->k1);
    Value inactive = select.getFalseValue();
    if (control == 0x49)
      EXPECT_EQ(
          inactive.getOwner<Bitcast>().getInput().getOwner<Load>().getSource(),
          target->zmm0);
    else
      EXPECT_EQ(inactive.getOwner<Constant>().getValue(),
                b.getI32IntegerAttr(0));
  }
}

TEST_F(X86VectorTest, MaskedTransfer) {
  auto read = lift({0x62, 0xf1, 0x7d, 0x49, 0x6f, 0x00});
  ASSERT_TRUE(succeeded(read));
  auto load = cast<Store>(*read)
                  .getSource()
                  .getOwner<Bitcast>()
                  .getInput()
                  .getOwner<vector::MaskedLoad>();
  ASSERT_TRUE(load);
  auto type = b.getVectorType({16}, b.getI32Type());
  EXPECT_EQ(load.getType(), type);
  EXPECT_EQ(load.getPassThru()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->zmm0);
  EXPECT_EQ(load.getBase().getType(), RefType::get(type));

  auto write = lift({0x62, 0xf1, 0x7d, 0x49, 0x7f, 0x00});
  ASSERT_TRUE(succeeded(write));
  auto store = cast<vector::MaskedStore>(*write);
  EXPECT_EQ(store.getBase().getType(), RefType::get(type));
  EXPECT_EQ(store.getMask().getType(), getMaskType(type));
  EXPECT_EQ(store.getValueToStore()
                .getOwner<Bitcast>()
                .getInput()
                .getOwner<Load>()
                .getSource(),
            target->zmm0);
}

TEST_F(X86VectorTest, MaskedMemorySource) {
  for (uint8_t control : {0x49, 0x59}) {
    auto result = lift({0x62, 0xf1, 0x75, control, 0xfe, 0x00});
    ASSERT_TRUE(succeeded(result));
    auto store = cast<Store>(*result);
    auto select =
        store.getSource().getOwner<Bitcast>().getInput().getOwner<Select>();
    auto add = select.getTrueValue().getOwner<Add>();
    ASSERT_TRUE(add);
    Value rhs = add.getRhs();
    if (control == 0x49) {
      auto load = rhs.getOwner<vector::MaskedLoad>();
      ASSERT_TRUE(load);
      EXPECT_EQ(load.getMask(), select.getCondition());
      continue;
    }
    auto broadcast = rhs.getOwner<vector::Broadcast>();
    ASSERT_TRUE(broadcast);
    auto load = broadcast.getSource().getOwner<vector::MaskedLoad>();
    EXPECT_EQ(load.getType(), b.getVectorType({1}, b.getI32Type()));
    auto any = load.getMask().getOwner<Bitcast>().getInput().getOwner<ULt>();
    EXPECT_EQ(any.getRhs(),
              select.getCondition().getOwner<Bitcast>().getInput());
  }
}
} // namespace
