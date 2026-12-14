//===- BuiltinOpsTest.cpp - Tests for built-in expressions ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinOps.h"
#include "TestArchitecture.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(BuiltinOpsTest, IntegerWidths) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value byte = b.unknown(b.getI8Type());
  auto bit = b.eq(byte, byte);
  auto sum = b.add(bit, 1);
  ASSERT_TRUE(succeeded(verify(sum)));
  EXPECT_EQ(sum.getType(), b.getI1Type());
  EXPECT_TRUE(succeeded(verify(b.zext(b.getI32Type(), bit))));
  EXPECT_TRUE(succeeded(verify(b.zext(b.getI32Type(), byte))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.zext(b.getI8Type(), byte))));
  EXPECT_TRUE(failed(verify(b.zext(b.getI1Type(), byte))));
}

TEST(BuiltinOpsTest, Exchange) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto ref = b.deref(target->a.getType(), b.constant(b.getI64Type(), 0));
  auto exchange = b.exchange(ref, target->a);
  ASSERT_TRUE(succeeded(verify(exchange)));
  auto effects = getEffectsRecursively(exchange);
  ASSERT_TRUE(effects);
  EXPECT_EQ(effects->size(), 4u);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.exchange(ref, target->wide))));
}

TEST(BuiltinOpsTest, ControlFlow) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto nop = b.nop();
  ASSERT_TRUE(succeeded(verify(nop)));
  EXPECT_TRUE(getEffectsRecursively(nop)->empty());
  auto call = b.call(b.constant(b.getI32Type(), 0x1000));
  ASSERT_TRUE(succeeded(verify(call)));
  EXPECT_EQ(call.getControlFlow().getTarget(), 0x1000u);
  EXPECT_EQ(call.getControlFlow().getKind(), ControlFlow::Kind::Call);
  call.getTargetMutable().set(b.load(target->a));
  EXPECT_FALSE(call.getControlFlow().getTarget());
  auto trap = b.trap(b.constant(b.getI8Type(), 3));
  ASSERT_TRUE(succeeded(verify(trap)));
  EXPECT_EQ(trap.getControlFlow().getKind(), ControlFlow::Kind::Trap);
  auto jump = b.jump(0xffffffff80000000ULL);
  ASSERT_TRUE(succeeded(verify(jump)));
  auto iface = cast<ControlFlowInterface>(jump.getInstruction());
  EXPECT_EQ(iface.getControlFlow().getTarget(), 0xffffffff80000000ULL);
  jump.getTargetMutable().set(b.load(target->a));
  EXPECT_EQ(iface.getControlFlow().getKind(), ControlFlow::Kind::Jump);
  EXPECT_FALSE(iface.getControlFlow().getTarget());
  auto ret = b.ret();
  ASSERT_TRUE(succeeded(verify(ret)));
  EXPECT_FALSE(ret.getValue());
  EXPECT_EQ(ret.getControlFlow().getKind(), ControlFlow::Kind::Return);
  auto value = b.ret(target->a);
  EXPECT_EQ(value.getValue(), target->a);
  std::string text;
  llvm::raw_string_ostream os(text);
  os << jump << ", " << ret << ", " << value;
  EXPECT_EQ(text, "jump a, return, return a");
}

TEST(BuiltinOpsTest, CarryInput) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  Value y = b.unknown(b.getI32Type());
  Value bit = b.eq(x, y);
  auto sum = b.addCarry(x, y, bit);
  EXPECT_EQ(sum.getCarry(), bit);
  EXPECT_EQ(sum.getType(), x.getType());
  EXPECT_TRUE(succeeded(verify(b.subBorrow(sum, y, bit))));
  Value vec = b.unknown(b.getVectorType({4}, b.getI16Type()));
  EXPECT_TRUE(succeeded(verify(b.addCarry(vec, vec, b.eq(vec, vec)))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.addCarry(x, y, x))));
  EXPECT_TRUE(failed(verify(b.subBorrow(x, bit, bit))));
  EXPECT_TRUE(failed(verify(b.subBorrow(vec, vec, bit))));
}

TEST(BuiltinOpsTest, BitCounts) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto vec = b.getVectorType({4}, b.getI16Type());
  Value y = b.unknown(vec);
  EXPECT_EQ(b.ctlz(x).getType(), x.getType());
  EXPECT_EQ(b.cttz(y).getType(), vec);
  EXPECT_TRUE(succeeded(verify(b.ctpop(y))));
  std::string text;
  llvm::raw_string_ostream os(text);
  os << b.ctlz(b.cttz(b.ctpop(x)));
  EXPECT_EQ(text, "ctlz(cttz(ctpop(?)))");
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.ctlz(b.constant(1.0)))));
  EXPECT_TRUE(failed(verify(CtPop::create(b, b.getI16Type(), x))));
}

TEST(BuiltinOpsTest, OrderedComparisons) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.constant(1.0);
  Value y = b.constant(2.0);
  EXPECT_TRUE(succeeded(verify(b.eq(x, y))));
  auto less = b.lt(x, y);
  EXPECT_TRUE(succeeded(verify(less)));
  EXPECT_EQ(less.getType(), b.getI1Type());
  auto vec = b.getVectorType({4}, b.getF32Type());
  Value lhs = b.unknown(vec);
  Value rhs = b.unknown(vec);
  EXPECT_EQ(b.lt(lhs, rhs).getType(), b.getVectorType({4}, b.getI1Type()));
  EXPECT_TRUE(succeeded(verify(b.eq(lhs, lhs))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.lt(x, lhs))));
  EXPECT_TRUE(failed(verify(b.lt(less, less))));
  EXPECT_TRUE(failed(verify(b.eq(x, less))));
}

TEST(BuiltinOpsTest, NumericCasts) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto floats = b.getVectorType({4}, b.getF32Type());
  auto halves = b.getVectorType({4}, b.getF16Type());
  auto ints = b.getVectorType({4}, b.getI32Type());
  Value rounding = b.constant(b.getI2Type(), 2);
  Value x = b.unknown(ints);
  Value y = b.sitofp(floats, x, rounding);
  EXPECT_TRUE(succeeded(verify(b.fptosi(ints, y))));
  EXPECT_TRUE(succeeded(verify(b.fptoui(ints, b.uitofp(floats, x), rounding))));
  auto narrow = b.truncf(halves, y, rounding);
  EXPECT_EQ(narrow.getRoundingMode(), rounding);
  EXPECT_TRUE(succeeded(verify(b.extf(floats, narrow))));
  EXPECT_TRUE(succeeded(verify(b.fptosi(b.getI32Type(), b.constant(1.0)))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.extf(halves, y))));
  EXPECT_TRUE(failed(verify(b.truncf(floats, y))));
  EXPECT_TRUE(failed(verify(b.truncf(halves, y, x))));
  EXPECT_TRUE(failed(verify(b.sitofp(floats, y))));
  EXPECT_TRUE(failed(verify(b.fptoui(b.getI32Type(), y))));
  EXPECT_TRUE(
      failed(verify(b.fptosi(b.getVectorType({8}, b.getI32Type()), y))));
}

TEST(BuiltinOpsTest, ReturnTarget) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value address = b.constant(b.getI64Type(), 42);
  Value value = b.unknown(b.getI64Type());
  auto ret = b.ret({}, address);
  ASSERT_TRUE(succeeded(verify(ret)));
  EXPECT_FALSE(ret.getValue());
  EXPECT_EQ(ret.getTarget(), address);
  EXPECT_EQ(ret.getControlFlow().getTarget(), 42u);
  std::string text;
  llvm::raw_string_ostream os(text);
  os << ret;
  EXPECT_EQ(text, "return to 42");

  auto both = b.ret(value, address);
  ASSERT_TRUE(succeeded(verify(both)));
  EXPECT_EQ(both.getValue(), value);
  EXPECT_EQ(both.getTarget(), address);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.ret({}, b.unknown(b.getF32Type())))));
  auto check = [&](ArrayRef<int32_t> sizes) {
    both->setAttr(Return::getOperandSegmentSizeAttr(),
                  b.getDenseI32ArrayAttr(sizes));
    EXPECT_TRUE(failed(verify(both)));
  };
  check({2, 0});
  check({0, 2});
  check({-1, 3});
  check({1, 0});
  check({1, 1, 0});
  both->removeAttr(Return::getOperandSegmentSizeAttr());
  EXPECT_TRUE(failed(verify(both)));
}

TEST(BuiltinOpsTest, Location) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Location loc = ByteRangeLoc::get(&ctx, 8, 2);
  auto value = Constant::create(builder, loc, builder.getI8Type(), 4);
  EXPECT_EQ(value.getLoc(), loc);
  auto sum = Add::create(builder, value, value);
  EXPECT_TRUE(isa<UnknownLoc>(sum.getLoc()));
  sum->setLoc(loc);
  EXPECT_EQ(sum.getLoc(), value.getLoc());
}

TEST(BuiltinOpsTest, ImplicitLocation) {
  BIRContext ctx;
  OpBuilder::Listener listener;
  OpBuilder outer(&ctx, &listener);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto site = ByteRangeLoc::get(&ctx, 8, 3);
  auto other = ByteRangeLoc::get(&ctx, 11, 1);
  ImplicitLocOpBuilder b(site, outer);
  EXPECT_EQ(b.getListener(), &listener);
  auto sum = b.add(b.load(target->esp), 4);
  EXPECT_EQ(sum.getLoc(), site);
  EXPECT_EQ(sum.getLhs().getOwner()->getLoc(), site);
  EXPECT_EQ(sum.getRhs().getOwner()->getLoc(), site);
  EXPECT_EQ(b.store(target->esp, sum).getLoc(), site);
  EXPECT_EQ(Add::create(b, other, sum, sum).getLoc(), other);
  EXPECT_EQ(Add::create(b, sum, sum).getLoc(), site);
  b.setLoc(other);
  EXPECT_EQ(b.create<Add>(sum, sum).getLoc(), other);
  EXPECT_EQ(sum.getLoc(), site);
  EXPECT_TRUE(isa<UnknownLoc>(outer.getLoc()));
  EXPECT_EQ(ImplicitLocOpBuilder(site).getContext(), &ctx);
}

static_assert(sizeof(Add) == sizeof(Instruction *));
static_assert(Add::hasTrait<OpTrait::IsCommutative>());
static_assert(!Sub::hasTrait<OpTrait::IsCommutative>());

TEST(BuiltinOpsTest, DiagnoseMismatchedTypes) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  Location site = ByteRangeLoc::get(&ctx, 8, 2);
  Location input = ByteRangeLoc::get(&ctx, 4, 1);
  auto lhs = Unknown::create(builder, builder.getI32Type());
  auto rhs = Unknown::create(builder, input, builder.getI8Type());
  auto sum = Add::create(builder, site, lhs, rhs);
  SmallVector<Diagnostic> reports;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { reports.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(verify(sum)));
  ASSERT_EQ(reports.size(), 1u);
  auto &error = reports.front();
  EXPECT_EQ(error.getLocation(), site);
  EXPECT_EQ(error.str(), "'add' op operand #1 has type 'i8', expected 'i32'");
  SmallVector<Type> types;
  for (const auto &arg : error.getArguments())
    if (arg.getKind() == DiagnosticArgument::DiagnosticArgumentKind::Type)
      types.push_back(arg.getAsType());
  EXPECT_EQ(types, (SmallVector<Type>{rhs.getType(), lhs.getType()}));
  ASSERT_TRUE(llvm::hasSingleElement(error.getNotes()));
  EXPECT_EQ(error.getNotes().begin()->getLocation(), input);
}

TEST(BuiltinOpsTest, DiagnoseConstraints) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  SmallVector<std::string> messages;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { messages.push_back(diag.str()); });
  auto op = Constant::create(builder, builder.getI32Type(), IntegerAttr());
  EXPECT_TRUE(failed(verify(op)));
  op.setValue(builder.getI8IntegerAttr(1));
  EXPECT_TRUE(failed(verify(op)));
  auto val = Unknown::create(builder, builder.getNoneType());
  EXPECT_TRUE(failed(verify(Add::create(builder, val, val))));
  ASSERT_EQ(messages.size(), 3u);
  EXPECT_EQ(messages[0], "'constant' op property 'value' failed to satisfy "
                         "constraint: integer or floating-point value");
  EXPECT_EQ(messages[1],
            "'constant' op value must have the result element type");
  EXPECT_EQ(messages[2], "'add' op operand #0 must be scalar or vector of "
                         "numeric elements, but got 'none'");
}

TEST(BuiltinOpsTest, BuildExpression) {
  BIRContext context;
  OpBuilder b(&context);
  auto type = b.getIntegerType(32);
  auto lhs = Unknown::create(b, type);
  auto rhs = Unknown::create(b, type);
  auto product = Mul::create(b, lhs, rhs);
  auto difference = Sub::create(b, lhs, rhs);
  auto sum = Add::create(b, product, difference);
  Instruction *root = sum;
  EXPECT_TRUE(succeeded(verify(root)));
  EXPECT_TRUE(isa<Add>(root));
  EXPECT_TRUE(root->hasTrait<OpTrait::IsCommutative>());
  EXPECT_EQ(root->getName().getStringRef(), "add");
  EXPECT_EQ(sum.getLhs().getOwner(), product.getInstruction());
  EXPECT_EQ(sum.getRhs().getOwner(), difference.getInstruction());
  EXPECT_EQ(sum.getResult().getType(), type);
  EXPECT_EQ(sum.getLhs().getOwner<Mul>().getInstruction(),
            product.getInstruction());
  EXPECT_FALSE(sum.getLhs().getOwner<Sub>());
  EXPECT_EQ(sum.getLhsMutable().getOwner(), root);
  EXPECT_EQ(sum.getLhsMutable().getOperandNumber(), 0u);
  EXPECT_TRUE(product.getResult().hasOneUse());
  sum.getLhsMutable().set(difference);
  EXPECT_TRUE(product.getResult().use_empty());
  EXPECT_EQ(llvm::range_size(difference.getResult().getUses()), 2u);
}

TEST(BuiltinOpsTest, AssignmentOwnsTheSumOperand) {
  BIRContext context;
  OpBuilder builder(&context);
  auto *arch = context.getOrLoadArchitecture<test::TestArchitecture>();
  auto destination = arch->a;
  auto a = Load::create(builder, destination);
  auto b = Load::create(builder, arch->b);
  auto sum = Add::create(builder, a, b);
  auto assign = Store::create(builder, destination, sum);
  ASSERT_TRUE(succeeded(verify(assign)));
  EXPECT_EQ(assign->getNumResults(), 0u);
  EXPECT_EQ(assign.getSource().getOwner(), sum.getInstruction());
  ASSERT_TRUE(sum.getResult().hasOneUse());
  EXPECT_EQ(sum.getResult().use_begin()->getOwner(), assign.getInstruction());
  EXPECT_EQ(*a.getResult().user_begin(), sum.getInstruction());
  EXPECT_EQ(*b.getResult().user_begin(), sum.getInstruction());
  EXPECT_NE(assign.getDestination(), sum.getLhs());
  EXPECT_EQ(assign.getDestination(), a.getSource());
  EXPECT_EQ(destination.getName(), "a");
  EXPECT_TRUE(failed(verify(Store::create(builder, arch->wide, sum))));
}

TEST(BuiltinOpsTest, SharedDereference) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto ref = b.deref(b.getI32Type(), target->wide);
  EXPECT_EQ(ref.getAddress(), target->wide);
  EXPECT_EQ(ref.getAddress().getType(), b.getI64Type());
  EXPECT_EQ(ref.getType(), RefType::get(b.getI32Type()));
  auto sum = b.add(b.load(ref), 4);
  auto store = b.store(ref, sum);
  ASSERT_TRUE(succeeded(verify(store)));
  auto load = sum.getLhs().getOwner<Load>();
  ASSERT_TRUE(load);
  EXPECT_EQ(load.getType(), b.getI32Type());
  EXPECT_EQ(store.getDestination(), load.getSource());
  EXPECT_EQ(store.getDestination(), ref.getResult());
  EXPECT_TRUE(ref->getResult(0).hasNUses(2));

  auto address = cast<MemoryEffectOpInterface>(ref.getInstruction());
  auto read = cast<MemoryEffectOpInterface>(load.getInstruction());
  auto write = cast<MemoryEffectOpInterface>(store.getInstruction());
  EXPECT_TRUE(address.hasNoEffect());
  EXPECT_TRUE(read.getEffectOnValue<MemoryEffects::Read>(ref.getResult()));
  EXPECT_TRUE(write.getEffectOnValue<MemoryEffects::Write>(ref.getResult()));

  ref.getAddressMutable().set(b.load(target->a));
  std::string pretty, generic;
  llvm::raw_string_ostream os(pretty), genericOS(generic);
  os << store;
  store->print(genericOS, OpPrintingFlags().printGenericOpForm());
  EXPECT_EQ(pretty, "[a] = [a] + 4");
  EXPECT_NE(generic.find("ref<i32>"), std::string::npos);
}

TEST(BuiltinOpsTest, VerifyDereference) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto addr = b.unknown(b.getI64Type());
  auto ref = b.deref(b.getI32Type(), addr);
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(Deref::create(b, b.getI32Type(), addr))));
  EXPECT_TRUE(failed(verify(Deref::create(b, ref.getType(), ref))));
  EXPECT_TRUE(failed(verify(Load::create(b, b.getI64Type(), ref))));
  EXPECT_TRUE(failed(verify(b.store(ref, addr))));
  EXPECT_TRUE(failed(verify(Add::create(b, ref, ref))));
  EXPECT_TRUE(failed(verify(b.add(ref, ref))));
  EXPECT_TRUE(failed(verify(b.add(ref, 4))));
  EXPECT_TRUE(failed(verify(b.store(ref, ref))));
}

TEST(BuiltinOpsTest, AccessEffectsFollowOperands) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto load = b.load(arch->a);
  auto store = b.store(arch->b, load);
  auto read = cast<MemoryEffectOpInterface>(load.getInstruction());
  auto write = cast<MemoryEffectOpInterface>(store.getInstruction());
  EXPECT_TRUE(read.onlyHasEffect<MemoryEffects::Read>());
  EXPECT_TRUE(write.onlyHasEffect<MemoryEffects::Write>());
  EXPECT_TRUE(read.getEffectOnValue<MemoryEffects::Read>(arch->a));
  EXPECT_TRUE(write.getEffectOnValue<MemoryEffects::Write>(arch->b));
  store.getDestinationMutable().set(arch->a);
  EXPECT_TRUE(write.getEffectOnValue<MemoryEffects::Write>(arch->a));
  EXPECT_FALSE(write.getEffectOnValue<MemoryEffects::Write>(arch->b));
}

TEST(BuiltinOpsTest, StackPointerAdjustment) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value esp = ctx.getOrLoadArchitecture<test::TestArchitecture>()->esp;
  auto read = Load::create(b, esp);
  auto four = Constant::create(b, b.getI32Type(), 4);
  auto sum = Add::create(b, read, four);
  auto write = Store::create(b, esp, sum);
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getDestination(), read.getSource());
  EXPECT_NE(read.getResult(), Load::create(b, esp).getResult());
  EXPECT_TRUE(four->hasTrait<OpTrait::ConstantLike>());
  EXPECT_EQ(four.getValue(), b.getI32IntegerAttr(4));
  EXPECT_EQ(Constant::create(b, b.getI32IntegerAttr(4)).getValue(),
            four.getValue());
  four.setValue(b.getI64IntegerAttr(4));
  EXPECT_TRUE(failed(verify(write)));
}

TEST(BuiltinOpsTest, StoreExpression) {
  BIRContext ctx;
  OpBuilder builder(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  Value a = arch->a, b = arch->b;
  auto write = builder.store(a, a + b);
  ASSERT_TRUE(succeeded(verify(write)));
  auto sum = write.getSource().getOwner<Add>();
  ASSERT_TRUE(sum);
  EXPECT_EQ(write.getDestination(), a);
  EXPECT_EQ(sum.getLhs(), a);
  EXPECT_EQ(sum.getRhs(), b);
  EXPECT_TRUE(a.hasNUses(2));
  EXPECT_TRUE(b.hasOneUse());

  Value esp = arch->esp;
  auto adjust = builder.store(esp, esp + 4);
  ASSERT_TRUE(succeeded(verify(adjust)));
  auto increment = adjust.getSource().getOwner<Add>();
  EXPECT_EQ(increment.getRhs().getOwner<Constant>().getValue(),
            builder.getI32IntegerAttr(4));
  EXPECT_TRUE(failed(verify(builder.store(a, a + arch->wide))));
  EXPECT_EQ(builder.store(a, b).getSource(), b);
}

TEST(BuiltinOpsTest, ElementwiseArithmetic) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getVectorType({16}, b.getI32Type());
  auto x = b.unknown(type);
  auto sum = b.add(x, 4);
  EXPECT_EQ(sum.getType(), type);
  EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(4));
  EXPECT_TRUE(succeeded(verify(b.mul(sum, b.sub(x, sum)))));
  auto dynamic = b.getVectorType({-1, -1}, b.getI32Type());
  auto unknown = b.getVectorType({-1}, b.getNoneType());
  EXPECT_TRUE(succeeded(verify(b.add(b.unknown(unknown), 4))));
  auto y = b.unknown(dynamic);
  auto add = b.add(y, y);
  EXPECT_EQ(add.getType(), dynamic);
  std::string text;
  llvm::raw_string_ostream os(text);
  os << type << ", " << dynamic << ", "
     << b.getVectorType({-1}, b.getNoneType());
  EXPECT_EQ(text, "vector<16xi32>, vector<?x?xi32>, vector<?x?>");
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.add(x, y))));
  EXPECT_TRUE(failed(
      verify(b.add(x, b.unknown(b.getVectorType({8}, b.getI64Type()))))));
  EXPECT_TRUE(failed(verify(b.add(x, b.unknown(b.getI32Type())))));
}

TEST(BuiltinOpsTest, FloatingPointConstants) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  EXPECT_EQ(b.constant(1.0f).getType(), b.getF32Type());
  auto scalar = b.constant(1.0);
  EXPECT_EQ(scalar.getType(), b.getF64Type());
  EXPECT_EQ(scalar.getValue(), b.getFloatAttr(b.getF64Type(), 1.0));
  auto type = b.getVectorType({8}, b.getF32Type());
  auto array = Constant::create(b, type, b.getFloatAttr(b.getF32Type(), 2.5));
  EXPECT_TRUE(succeeded(verify(array)));
  EXPECT_EQ(b.constant(type, 0).getValue(),
            b.getFloatAttr(b.getF32Type(), 0.0));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(Constant::create(b, type, scalar.getValue()))));
}

TEST(BuiltinOpsTest, FractionalLiterals) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto one = b.constant(1.0);
  Value sum = one + 2.5;
  Value diff = 0.25 - sum;
  Value product = diff * 1.5;
  Value quotient = product / 0.125;
  ASSERT_TRUE(succeeded(verify(quotient.getOwner())));
  std::string text;
  llvm::raw_string_ostream(text) << quotient;
  EXPECT_EQ(text, "(0.25 - (1.0 + 2.5)) * 1.5 / 0.125");

  auto type = b.getVectorType({4}, b.getF32Type());
  auto v = b.constant(type, 1.25);
  auto add = b.add(v, 2.5);
  EXPECT_EQ(add.getType(), type);
  EXPECT_EQ(add.getRhs().getOwner<Constant>().getValue(),
            b.getFloatAttr(b.getF32Type(), 2.5));
  EXPECT_TRUE(succeeded(verify(add)));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.add(b.unknown(b.getI32Type()), 1.25))));
}

TEST(BuiltinOpsTest, FloatingPointExpression) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto one = b.constant(1.0), two = b.constant(2.0);
  Value sum = one + two;
  auto add = sum.getOwner<Add>();
  ASSERT_TRUE(add);
  EXPECT_EQ(add.getType(), b.getF64Type());
  EXPECT_FALSE(add.getRoundingMode());
  EXPECT_EQ(add->getNumOperands(), 2u);
  EXPECT_TRUE(succeeded(verify(add)));
  std::string text;
  llvm::raw_string_ostream(text) << sum;
  EXPECT_EQ(text, "1.0 + 2.0");
  std::string generic;
  llvm::raw_string_ostream os(generic);
  add->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(generic.find("(f64, f64) -> f64"), std::string::npos) << generic;
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.add(one, b.constant(b.getI64Type(), 2)))));
  EXPECT_TRUE(failed(verify(b.bitAnd(one, two))));
}

TEST(BuiltinOpsTest, FloatingPoint) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto mode = b.unknown(b.getI2Type());
  for (auto element : {b.getF16Type(), b.getF32Type(), b.getF64Type()}) {
    auto x = b.unknown(element);
    EXPECT_TRUE(succeeded(verify(b.sqrt(b.add(x, x, mode), mode))));
    auto type = b.getVectorType({4}, element);
    auto v = b.unknown(type);
    auto fused = b.fma(v, v, v, mode);
    EXPECT_TRUE(succeeded(verify(fused)));
    EXPECT_EQ(fused.getType(), type);
    EXPECT_EQ(fused.getRoundingMode(), mode.getResult());
  }
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  auto bytes = b.unknown(b.getVectorType({4}, b.getI8Type()));
  auto x = b.unknown(b.getF32Type());
  EXPECT_TRUE(failed(verify(b.add(bytes, bytes, mode))));
  EXPECT_TRUE(failed(verify(b.mul(x, x, x))));
  EXPECT_TRUE(failed(verify(b.div(x, b.unknown(b.getF64Type()), mode))));
  EXPECT_TRUE(failed(verify(
      b.fma(x, x, b.unknown(b.getVectorType({1}, b.getF32Type())), mode))));
}

TEST(BuiltinOpsTest, ElementwiseShifts) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getVectorType({8}, b.getI16Type());
  auto x = b.unknown(type);
  auto counts = b.unknown(type);
  auto shifted = b.shl(x, counts);
  EXPECT_EQ(shifted.getType(), type);
  EXPECT_TRUE(succeeded(verify(b.ashr(shifted, b.constant(type, 16)))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.lshr(x, b.constant(b.getI16Type(), 1)))));
}

TEST(BuiltinOpsTest, BitwiseArithmetic) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getVectorType({16}, b.getI8Type());
  auto a = b.unknown(type);
  auto x = b.bitAnd(a, b.bitOr(a, b.bitXor(a, b.add(a, 1))));
  ASSERT_TRUE(succeeded(verify(x)));
  EXPECT_EQ(x.getType(), type);
  std::string text;
  llvm::raw_string_ostream(text) << x;
  EXPECT_EQ(text, "? & (? | ? ^ ? + 1)");
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.bitXor(a, b.unknown(b.getI8Type())))));
}

TEST(BuiltinOpsTest, ElementwiseComparison) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getVectorType({-1, 4}, b.getI16Type());
  auto x = b.unknown(type);
  auto y = b.unknown(type);
  auto mask = b.getVectorType({-1, 4}, b.getI1Type());
  EXPECT_EQ(b.eq(x, y).getType(), mask);
  EXPECT_EQ(b.ult(x, y).getType(), mask);
  EXPECT_TRUE(succeeded(verify(b.select(b.slt(x, y), x, y))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(Eq::create(b, b.getI1Type(), x, y))));
  EXPECT_TRUE(failed(verify(b.slt(x, b.unknown(b.getI16Type())))));
}

TEST(BuiltinOpsTest, ElementwiseCasts) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto bytes = b.getVectorType({-1, 4}, b.getI8Type());
  auto words = b.getVectorType({-1, 4}, b.getI16Type());
  auto x = b.unknown(bytes);
  EXPECT_TRUE(succeeded(verify(b.trunc(bytes, b.sext(words, x)))));
  EXPECT_TRUE(succeeded(verify(b.zext(words, x))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.zext(b.getI16Type(), x))));
  EXPECT_TRUE(failed(verify(b.sext(b.getVectorType({4}, b.getI16Type()), x))));
  EXPECT_TRUE(failed(verify(b.trunc(words, x))));
  EXPECT_TRUE(failed(verify(b.zext(words, b.unknown(b.getI8Type())))));
}

TEST(BuiltinOpsTest, VectorSelection) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto i128 = b.getIntegerType(128);
  auto type = b.getVectorType({4}, b.getI32Type());
  auto x = b.bitcast(type, b.unknown(i128));
  auto mask = b.bitcast(getMaskType(type),
                        b.trunc(b.getI4Type(), b.unknown(b.getI64Type())));
  auto result = b.select(mask, x, b.constant(type, 0));
  EXPECT_TRUE(succeeded(verify(b.bitcast(i128, result))));
  EXPECT_EQ(result.getCondition().getType(),
            b.getVectorType({4}, b.getI1Type()));
  EXPECT_TRUE(
      succeeded(verify(b.sext(b.getI64Type(), b.unknown(b.getI8Type())))));
  ScopedDiagnosticHandler handler(&ctx, [](Diagnostic &) {});
  EXPECT_TRUE(failed(verify(b.bitcast(type, b.unknown(b.getI64Type())))));
  EXPECT_TRUE(failed(verify(b.select(x, x, x))));
  EXPECT_TRUE(failed(verify(b.select(mask, x, mask))));
  EXPECT_TRUE(failed(verify(b.trunc(i128, b.unknown(i128)))));
}

TEST(BuiltinOpsTest, WideConstantBuilder) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto type = b.getIntegerType(128);
  auto highBit = b.getIntegerAttr(type, APInt::getOneBitSet(128, 127));
  auto sum = b.add(b.unknown(type), b.constant(highBit));
  ASSERT_TRUE(succeeded(verify(sum)));
  EXPECT_EQ(sum.getType(), type);
  EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(), highBit);
}

TEST(BuiltinOpsTest, PreserveOperands) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  Value x = target->a, y = target->b;
  for (Instruction *op :
       {b.add(x, y).getInstruction(), b.sub(x, y).getInstruction(),
        b.mul(x, y).getInstruction(), b.eq(x, y).getInstruction(),
        b.slt(x, y).getInstruction(), b.ult(x, y).getInstruction()}) {
    EXPECT_EQ(op->getOperand(0), x);
    EXPECT_EQ(op->getOperand(1), y);
  }
  EXPECT_EQ(b.zext(b.getI64Type(), x).getInput(), x);
  EXPECT_EQ(b.jump(x).getTarget(), x);
  EXPECT_EQ(b.ret(x).getValue(), x);
  EXPECT_EQ(b.store(x, y).getSource(), y);
  EXPECT_EQ(b.deref(b.getI8Type(), x).getAddress(), x);
  auto read = b.load(x);
  EXPECT_EQ(read.getSource(), x);
  EXPECT_EQ(b.add(read, y).getLhs(), read.getResult());
}

TEST(BuiltinOpsTest, SingleResultArithmetic) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto x = b.load(target->a);
  auto y = b.load(target->b);
  EXPECT_EQ((x + 4).getOwner<Add>().getLhs(), x.getResult());
  EXPECT_EQ((4 + x).getOwner<Add>().getRhs(), x.getResult());
  EXPECT_EQ((x - 4).getOwner<Sub>().getLhs(), x.getResult());
  EXPECT_EQ((4 - x).getOwner<Sub>().getRhs(), x.getResult());
  auto difference = (x - y).getOwner<Sub>();
  EXPECT_EQ(difference.getLhs(), x.getResult());
  EXPECT_EQ(difference.getRhs(), y.getResult());
  auto sum = (x + y).getOwner<Add>();
  EXPECT_EQ((sum + 4).getOwner<Add>().getLhs(), sum.getResult());
  EXPECT_EQ((x * y).getOwner<Mul>().getRhs(), y.getResult());
  EXPECT_TRUE(target->a.hasOneUse());
  EXPECT_TRUE(target->b.hasOneUse());
}

TEST(BuiltinOpsTest, ArithmeticBuilders) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  auto sum = b.add(arch->a, 4);
  auto square = b.mul(sum, sum);
  auto write = b.store(arch->a, b.sub(1, square));
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(sum.getLhs(), arch->a);
  EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(4));
  EXPECT_EQ(square.getLhs(), sum.getResult());
  EXPECT_EQ(square.getRhs(), sum.getResult());
  EXPECT_TRUE(sum.getResult().hasNUses(2));
  auto difference = write.getSource().getOwner<Sub>();
  EXPECT_EQ(difference.getLhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(1));
  EXPECT_EQ(difference.getRhs(), square.getResult());
  auto two = b.constant(b.getI32Type(), 2);
  EXPECT_TRUE(succeeded(verify(b.add(b.mul(two, 4), b.sub(two, 1)))));
}

TEST(BuiltinOpsTest, ReuseExpression) {
  BIRContext ctx;
  auto *arch = ctx.getOrLoadArchitecture<test::TestArchitecture>();
  Value sum = arch->a + arch->b;
  Value product = sum * sum;
  auto mul = product.getOwner<Mul>();
  EXPECT_EQ(mul.getLhs(), sum);
  EXPECT_EQ(mul.getRhs(), sum);
  EXPECT_TRUE(sum.hasNUses(2));
  Value difference = 4 - arch->a;
  sum.getOwner<Add>().getRhsMutable().set(difference);
  EXPECT_EQ(mul.getLhs().getOwner<Add>().getRhs(), difference);
  EXPECT_EQ(mul.getRhs().getOwner<Add>().getRhs(), difference);
  mul.getLhsMutable().set(difference);
  EXPECT_EQ(mul.getLhs(), difference);
  EXPECT_EQ(mul.getRhs(), sum);
  EXPECT_TRUE(sum.hasOneUse());
}

TEST(BuiltinOpsTest, EraseSharedExpression) {
  BIRContext context;
  OpBuilder b(&context);
  auto leaf = Unknown::create(b, b.getIntegerType(32));
  auto shared = Sub::create(b, leaf, leaf);
  auto first = Mul::create(b, shared, shared);
  auto second = Add::create(b, shared, leaf);
  first->erase();
  EXPECT_TRUE(shared.getResult().hasOneUse());
  EXPECT_EQ(*shared.getResult().user_begin(), second.getInstruction());
  second->erase();
  EXPECT_TRUE(shared->use_empty());
  shared->erase();
  EXPECT_TRUE(leaf->use_empty());
}

TEST(BuiltinOpsTest, VerifyNestedExpressions) {
  BIRContext context;
  OpBuilder b(&context);
  auto a = Unknown::create(b, b.getIntegerType(32));
  auto b64 = Unknown::create(b, b.getIntegerType(64));
  auto child = Add::create(b, a, b64);
  auto root = Mul::create(b, child, child);
  EXPECT_TRUE(succeeded(verify(root, /*verifyRecursively=*/false)));
  EXPECT_TRUE(failed(verify(root)));
  child.getRhsMutable().set(a);
  EXPECT_TRUE(succeeded(verify(root)));
  child.getRhsMutable().set(root);
  EXPECT_TRUE(failed(verify(root)));
  child.getRhsMutable().drop();
  EXPECT_TRUE(failed(verify(root)));
}

TEST(BuiltinOpsTest, VerifyDeepSharedExpressions) {
  BIRContext context;
  OpBuilder b(&context);
  Instruction *root = Unknown::create(b, b.getIntegerType(32));
  for (int i = 0; i != 10000; ++i)
    root = Add::create(b, root, root);
  EXPECT_TRUE(succeeded(verify(root)));
}

TEST(BuiltinOpsTest, CheckOperandAndResultTypes) {
  BIRContext context;
  OpBuilder b(&context);
  auto b32 = b.getIntegerType(32);
  auto b64 = b.getIntegerType(64);
  Instruction *lhs = Unknown::create(b, b32);
  Instruction *rhs = Unknown::create(b, b64);
  EXPECT_TRUE(failed(verify(Add::create(b, lhs, rhs))));
  EXPECT_TRUE(failed(verify(Add::create(b, b64, lhs, lhs))));
  EXPECT_TRUE(succeeded(verify(Add::create(b, b32, lhs, lhs))));
}
} // namespace
