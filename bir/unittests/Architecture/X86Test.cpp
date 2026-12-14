//===- X86Test.cpp - X86 architecture tests -------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
constexpr StringRef arithmeticFlags =
    " {flags = #x86.flags<read = [], written = [#x86.cf, #x86.pf, #x86.af, "
    "#x86.zf, #x86.sf, #x86.of], undefined = []>}";

TEST(X86Test, Decode) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  uint8_t bytes[] = {0x48, 0x83, 0xc0, 0x01, 0x90};
  auto image = b.getStringAttr("image");
  auto add = target->decode(bytes, 0x1000, image);
  ASSERT_TRUE(succeeded(add));
  EXPECT_EQ(add->loc, ByteRangeLoc::get(&ctx, 0x1000, 4, image));
  EXPECT_EQ(add->getMnemonic(), "ADD");
  EXPECT_EQ(target, ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64));
  EXPECT_EQ(ctx.getLoadedArchitecture<X86>(x86::Mode::Legacy32), nullptr);
  auto *legacy = ctx.getOrLoadArchitecture<X86>(x86::Mode::Legacy32);
  EXPECT_NE(target, legacy);
  EXPECT_NE(target->eax, legacy->eax);
  EXPECT_EQ(legacy, ctx.getLoadedArchitecture<X86>(x86::Mode::Legacy32));
  auto dec = legacy->decode(bytes, 0x1000, image);
  ASSERT_TRUE(succeeded(dec));
  EXPECT_EQ(dec->getMnemonic(), "DEC");
  EXPECT_EQ(dec->loc.getLength(), 1u);
  bytes[0] = 0;
  EXPECT_EQ(add->bytes.getValue().size(), 4u);
  EXPECT_EQ(add->bytes.getValue()[0], 0x48);
  EXPECT_NE(add->getText().find("rax"), std::string::npos);
  auto branch = target->decode({0x75, 0xfc}, 0x1004);
  ASSERT_TRUE(succeeded(branch));
  EXPECT_EQ(branch->getControlFlow().getKind(),
            ControlFlow::Kind::ConditionalJump);
  EXPECT_EQ(branch->getControlFlow().getTarget(), 0x1002u);
}

TEST(X86Test, InstructionForms) {
  BIRContext ctx;
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto reg = target->decode({0x01, 0xd8}, 0);
  auto imm = target->decode({0x83, 0xc0, 1}, 2);
  auto mem = target->decode({0x03, 0x03}, 5);
  ASSERT_TRUE(succeeded(reg) && succeeded(imm) && succeeded(mem));
  EXPECT_EQ(reg->getIClass(), XED_ICLASS_ADD);
  EXPECT_EQ(imm->getIClass(), XED_ICLASS_ADD);
  EXPECT_EQ(mem->getIClass(), XED_ICLASS_ADD);
  EXPECT_EQ(reg->getIForm(), XED_IFORM_ADD_GPRv_GPRv_01);
  EXPECT_EQ(imm->getIForm(), XED_IFORM_ADD_GPRv_IMMb);
  EXPECT_EQ(mem->getIForm(), XED_IFORM_ADD_GPRv_MEMv);
  EXPECT_EQ(mem->getIFormName(), "ADD_GPRv_MEMv");
}

TEST(X86Test, LiftJump) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  for (auto [mode, width] : {std::pair{x86::Mode::Legacy16, 16u},
                             std::pair{x86::Mode::Legacy32, 32u},
                             std::pair{x86::Mode::Long64, 64u}}) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    auto branch = target->decode({0xeb, 0xfd}, 0);
    ASSERT_TRUE(succeeded(branch));
    auto lifted = branch->lift(b);
    ASSERT_TRUE(succeeded(lifted));
    auto jump = cast<Jump>(*lifted);
    EXPECT_EQ(jump.getTarget().getType(), b.getIntegerType(width));
    EXPECT_EQ(jump.getTarget().getOwner<Constant>().getValue(),
              branch->getBranchTarget());
    auto flow = cast<ControlFlowInterface>(*lifted).getControlFlow();
    EXPECT_EQ(flow.getKind(), ControlFlow::Kind::Jump);
    EXPECT_EQ(flow.getTarget(), APInt::getAllOnes(width).getZExtValue());
  }

  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto *legacy = ctx.getOrLoadArchitecture<X86>(x86::Mode::Legacy32);
  // A near jump with a 16-bit operand size truncates the new IP.
  auto nearJump = legacy->decode({0x66, 0xe9, 0x02, 0x00}, 0xfffc);
  ASSERT_TRUE(succeeded(nearJump));
  EXPECT_EQ(nearJump->getBranchTarget(), b.getI16IntegerAttr(2));
  EXPECT_EQ(nearJump->getControlFlow().getTarget(), 2u);

  auto indirect = target->decode({0xff, 0xe0}, 0x40);
  ASSERT_TRUE(succeeded(indirect));
  EXPECT_FALSE(indirect->getBranchTarget());
  auto lifted = indirect->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto jump = cast<Jump>(*lifted);
  EXPECT_EQ(jump.getTarget().getOwner<Load>().getSource(), target->rax);
  EXPECT_FALSE(jump.getControlFlow().getTarget());
}

TEST(X86Test, TrapAndPadding) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto check = [&](ArrayRef<uint8_t> bytes, unsigned vector) {
    auto inst = target->decode(bytes, 0x1000);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root));
    ASSERT_TRUE(succeeded(verify(*root)));
    EXPECT_EQ((*root)->getLoc(), inst->loc);
    if (!vector) {
      EXPECT_TRUE(isa<Nop>(*root));
      return;
    }
    auto trap = cast<Trap>(*root);
    EXPECT_EQ(trap.getCode().getOwner<Constant>().getValue(),
              b.getI8IntegerAttr(vector));
    EXPECT_EQ(trap.getControlFlow().getKind(), ControlFlow::Kind::Trap);
    EXPECT_EQ(inst->getControlFlow().getKind(), ControlFlow::Kind::Trap);
  };
  check({0x90}, 0);
  check({0x0f, 0x1f, 0x40, 0x04}, 0);
  check({0xf1}, 1);
  check({0xcc}, 3);
  check({0xcd, 0x80}, 128);
  check({0x0f, 0xff, 0x00}, 6);
  check({0x0f, 0xb9, 0x00}, 6);
  check({0x0f, 0x0b}, 6);
  EXPECT_TRUE(target->rax.use_empty());
}

TEST(X86Test, AbsoluteJump) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto branch =
      target->decode({0xd5, 0x00, 0xa1, 0x08, 7, 6, 5, 4, 3, 2, 0x81}, 0x1000);
  ASSERT_TRUE(succeeded(branch));
  auto result = branch->lift(b);
  ASSERT_TRUE(succeeded(result));
  ASSERT_TRUE(succeeded(verify(*result)));
  EXPECT_EQ(branch->getControlFlow().getTarget(), 0x8102030405060708ULL);
  EXPECT_EQ(cast<Jump>(*result).getControlFlow().getTarget(),
            0x8102030405060708ULL);
}

TEST(X86Test, ConditionCodes) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  Attribute predicates[] = {
      x86::OverflowAttr::get(&ctx),   x86::NoOverflowAttr::get(&ctx),
      x86::BelowAttr::get(&ctx),      x86::AboveEqualAttr::get(&ctx),
      x86::EqualAttr::get(&ctx),      x86::NotEqualAttr::get(&ctx),
      x86::BelowEqualAttr::get(&ctx), x86::AboveAttr::get(&ctx),
      x86::SignAttr::get(&ctx),       x86::NoSignAttr::get(&ctx),
      x86::ParityAttr::get(&ctx),     x86::NoParityAttr::get(&ctx),
      x86::LessAttr::get(&ctx),       x86::GreaterEqualAttr::get(&ctx),
      x86::LessEqualAttr::get(&ctx),  x86::GreaterAttr::get(&ctx)};
  for (uint8_t i = 0; i < 16; ++i) {
    SCOPED_TRACE(i);
    auto branch = target->decode({uint8_t(0x70 + i), 0xfc}, 0x1000);
    ASSERT_TRUE(succeeded(branch));
    X86::InstructionStream stream(*target);
    auto result = stream.lift(*branch, b);
    ASSERT_TRUE(succeeded(result));
    ASSERT_TRUE(succeeded(verify(*result)));
    auto jump = cast<scf::If>(*result);
    EXPECT_FALSE(jump.elseBlock());
    EXPECT_TRUE(isa<Jump>(*std::next(jump.thenBlock()->begin())));
    auto flow = cast<ControlFlowInterface>(*result).getControlFlow();
    EXPECT_EQ(flow.getKind(), ControlFlow::Kind::ConditionalJump);
    EXPECT_EQ(flow.getTarget(), 0xffeu);
    auto predicate = cast<FlagConditionAttrInterface>(predicates[i]);
    auto expected = stream.getCondition(b, predicate);
    ASSERT_TRUE(succeeded(expected));
    EXPECT_EQ(jump.getCondition(), *expected);
    EXPECT_EQ(expected->getType(), b.getI1Type());
    auto flags = predicate.getFlagEffects();
    EXPECT_EQ(flags.getReadFlags().size(),
              branch->getFlags().getReadFlags().size());
    for (Attribute flag : flags.getReadFlags())
      EXPECT_TRUE(llvm::is_contained(branch->getFlags().getReadFlags(), flag));

    for (uint8_t opcode : {0x39, 0x01, 0x85}) {
      auto producer = target->decode({opcode, 0xd8}, 0);
      ASSERT_TRUE(succeeded(producer));
      auto root = producer->lift(b);
      ASSERT_TRUE(succeeded(root));
      auto *op = *root;
      if (auto store = dyn_cast<Store>(op))
        op = store.getSource().getOwner();
      auto writer = cast<FlagsInterface>(op);
      auto value = writer.materializeCondition(b, predicates[i]);
      ASSERT_TRUE(succeeded(value));
      EXPECT_EQ(value->getType(), b.getI1Type());
      EXPECT_TRUE(succeeded(verify(value->getOwner())));
    }

    auto set = target->decode({0x0f, uint8_t(0x90 + i), 0xc0}, 0);
    ASSERT_TRUE(succeeded(set));
    auto byte = stream.lift(*set, b);
    ASSERT_TRUE(succeeded(byte));
    ASSERT_TRUE(succeeded(verify(*byte)));
    auto store = cast<Store>(*byte);
    EXPECT_EQ(store.getDestination(), target->al);
    auto bit = store.getSource().getOwner<ZExt>().getInput();
    EXPECT_EQ(bit, *expected);

    auto move = target->decode({0x0f, uint8_t(0x40 + i), 0xc3}, 0);
    ASSERT_TRUE(succeeded(move));
    auto value = stream.lift(*move, b);
    ASSERT_TRUE(succeeded(value));
    ASSERT_TRUE(succeeded(verify(*value)));
    store = cast<Store>(*value);
    EXPECT_EQ(store.getDestination(), target->eax);
    auto select = store.getSource().getOwner<Select>();
    EXPECT_EQ(select.getCondition(), *expected);
    EXPECT_EQ(select.getTrueValue().getOwner<Load>().getSource(), target->ebx);
    EXPECT_EQ(select.getFalseValue().getOwner<Load>().getSource(), target->eax);
  }
}

TEST(X86Test, ExtendedConditionCodes) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto set = target->decode({0x62, 0xf4, 0x7f, 0x18, 0x44, 0xc0}, 0);
  ASSERT_TRUE(succeeded(set));
  auto extended = set->lift(b);
  ASSERT_TRUE(succeeded(extended));
  ASSERT_TRUE(succeeded(verify(*extended)));
  EXPECT_EQ(cast<Store>(*extended).getDestination(), target->rax);

  auto move = target->decode({0x62, 0x54, 0xa4, 0x18, 0x44, 0xf9}, 0);
  ASSERT_TRUE(succeeded(move));
  auto value = move->lift(b);
  ASSERT_TRUE(succeeded(value));
  ASSERT_TRUE(succeeded(verify(*value)));
  auto store = cast<Store>(*value);
  EXPECT_EQ(store.getDestination(), target->r11);
  auto select = store.getSource().getOwner<Select>();
  EXPECT_EQ(select.getTrueValue().getOwner<Load>().getSource(), target->r9);
  EXPECT_EQ(select.getFalseValue().getOwner<Load>().getSource(), target->r15);
}

TEST(X86Test, ReachingCondition) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  X86::InstructionStream stream(*target);
  auto cmp = target->decode({0x39, 0xd8}, 0);
  auto jl = target->decode({0x7c, 0xfc}, 2);
  ASSERT_TRUE(succeeded(cmp) && succeeded(jl));
  auto first = stream.lift(*cmp, b);
  ASSERT_TRUE(succeeded(first));
  auto sub = cast<Sub>(*first);
  EXPECT_TRUE(sub.getLhs().hasOneUse());
  auto second = stream.lift(*jl, b);
  ASSERT_TRUE(succeeded(second));
  auto less = cast<scf::If>(*second).getCondition().getOwner<SLt>();
  ASSERT_TRUE(less);
  EXPECT_EQ(less.getLhs(), sub.getLhs());
  EXPECT_EQ(less.getRhs(), sub.getRhs());
  EXPECT_TRUE(target->rflags.use_empty());
}

TEST(X86Test, PartialConditionWrites) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  X86::InstructionStream stream(*target);
  auto add = target->decode({0x83, 0xc0, 0x7f}, 0);
  auto inc = target->decode({0xff, 0xc3}, 3);
  auto jbe = target->decode({0x76, 0xfe}, 5);
  ASSERT_TRUE(succeeded(add) && succeeded(inc) && succeeded(jbe));
  auto first = stream.lift(*add, b);
  auto second = stream.lift(*inc, b);
  auto last = stream.lift(*jbe, b);
  ASSERT_TRUE(succeeded(first) && succeeded(second) && succeeded(last));
  ASSERT_TRUE(succeeded(verify(*last)));
  auto both = cast<scf::If>(*last).getCondition().getOwner<Or>();
  ASSERT_TRUE(both);
  EXPECT_EQ(both.getLhs().getOwner<ULt>().getLhs(),
            cast<Store>(*first).getSource());
  EXPECT_EQ(both.getRhs().getOwner<Eq>().getLhs(),
            cast<Store>(*second).getSource());
  EXPECT_TRUE(target->rflags.use_empty());
}

TEST(X86Test, ConditionalFaultingMove) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto checkLoad = [&](ArrayRef<uint8_t> bytes, bool nd) {
    auto inst = target->decode(bytes, 0);
    ASSERT_TRUE(succeeded(inst));
    auto lifted = inst->lift(b);
    ASSERT_TRUE(succeeded(lifted));
    ASSERT_TRUE(succeeded(verify(*lifted)));
    auto store = cast<Store>(*lifted);
    auto branch = store.getSource().getOwner<scf::If>();
    ASSERT_TRUE(branch);
    ASSERT_EQ(branch.getNumResults(), 1u);
    EXPECT_EQ(branch.getResult(0).getType(), store.getDestination().getType());
    auto source = branch.thenBlock()->back().getOperand(0).getOwner<Load>();
    ASSERT_TRUE(source);
    EXPECT_EQ(source->getBlock(), branch.thenBlock());
    auto ref = source.getSource().getOwner<Deref>();
    ASSERT_TRUE(ref);
    EXPECT_EQ(ref->getBlock(), branch.thenBlock());
    EXPECT_EQ(ref.getAddress().getOwner()->getBlock(), branch.thenBlock());
    auto fallback = branch.elseBlock()->back().getOperand(0);
    if (nd) {
      EXPECT_EQ(store.getDestination(), target->edx);
      EXPECT_EQ(fallback.getOwner<Load>().getSource(), target->eax);
    } else
      EXPECT_EQ(fallback.getOwner<Constant>().getValue(),
                b.getI32IntegerAttr(0));
  };
  checkLoad({0x62, 0xf4, 0x78, 0x08, 0x44, 0x01}, false);
  checkLoad({0x62, 0xf4, 0x68, 0x1c, 0x44, 0x01}, true);

  auto move = target->decode({0x62, 0xf4, 0x78, 0x0c, 0x44, 0x01}, 0);
  ASSERT_TRUE(succeeded(move));
  auto result = move->lift(b);
  ASSERT_TRUE(succeeded(result));
  ASSERT_TRUE(succeeded(verify(*result)));
  auto branch = cast<scf::If>(*result);
  EXPECT_FALSE(branch.elseBlock());
  EXPECT_EQ(branch.getNumResults(), 0u);
  auto store =
      cast<Store>(&*std::prev(branch.thenBlock()->back().getIterator()));
  EXPECT_TRUE(store.getDestination().getOwner<Deref>());
  EXPECT_EQ(store.getSource().getOwner<Load>().getSource(), target->eax);
}

TEST(X86Test, CountedLoop) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  for (uint8_t opcode : {0xe0, 0xe1, 0xe2}) {
    X86::InstructionStream stream(*target);
    auto cmp = target->decode({0x39, 0xd8}, 0);
    auto loop = target->decode({0x67, opcode, 0xfb}, 2);
    ASSERT_TRUE(succeeded(cmp) && succeeded(loop));
    auto previous = stream.lift(*cmp, b);
    auto result = stream.lift(*loop, b);
    ASSERT_TRUE(succeeded(previous) && succeeded(result));
    ASSERT_TRUE(succeeded(verify(*result)));
    auto region = cast<scf::ExecuteRegion>(*result);
    EXPECT_EQ(region.getControlFlow().getTarget(), 0u);
    EXPECT_EQ(region.getControlFlow().getKind(),
              ControlFlow::Kind::ConditionalJump);
    Value count;
    for (Instruction &op : region.getRegion().front()) {
      if (auto store = dyn_cast<Store>(&op)) {
        EXPECT_EQ(store.getDestination(), target->ecx);
        count = store.getSource();
        EXPECT_FALSE(count.getOwner<Sub>().getFlagsAttr());
      }
      if (auto branch = dyn_cast<scf::If>(&op)) {
        Value condition = branch.getCondition();
        if (opcode != 0xe2) {
          auto both = condition.getOwner<And>();
          Value test = both.getRhs();
          if (opcode == 0xe0)
            test = test.getOwner<Xor>().getLhs();
          EXPECT_EQ(test.getOwner<Eq>().getLhs(),
                    cast<Sub>(*previous).getLhs());
          condition = both.getLhs();
        }
        EXPECT_EQ(condition.getOwner<ULt>().getRhs(), count);
      }
    }
    ASSERT_TRUE(count);
  }
  EXPECT_TRUE(target->rflags.use_empty());
}

TEST(X86Test, PushImmediate) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  for (auto mode :
       {x86::Mode::Long64, x86::Mode::Legacy32, x86::Mode::Legacy16}) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    auto inst = target->decode({0x6a, 0xff}, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root));
    ASSERT_TRUE(succeeded(verify(*root)));
    Value sp = target->getStackPointer();
    auto type = cast<IntegerType>(sp.getType());
    SmallVector<Store> writes;
    for (Instruction &op : cast<scf::ExecuteRegion>(*root).getRegion().front())
      if (auto store = dyn_cast<Store>(&op))
        writes.push_back(store);
    ASSERT_EQ(writes.size(), 2u);
    EXPECT_EQ(writes.front().getSource().getOwner<Constant>().getValue(),
              b.getIntegerAttr(type, -1));
    EXPECT_EQ(writes.back().getDestination(), sp);
    auto next = writes.back().getSource().getOwner<Sub>();
    EXPECT_EQ(next.getLhs().getOwner<Load>().getSource(), sp);
    EXPECT_EQ(next.getRhs().getOwner<Constant>().getValue(),
              b.getIntegerAttr(type, type.getWidth() / 8));
    Value address =
        writes.front().getDestination().getOwner<Deref>().getAddress();
    if (target->ssbase)
      address = address.getOwner<Add>().getRhs();
    if (auto extended = address.getOwner<ZExt>())
      address = extended.getInput();
    EXPECT_EQ(address, next.getResult());
  }
}

TEST(X86Test, PopAndLeave) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto check = [&](ArrayRef<uint8_t> bytes, Value base, Value dest) {
    auto inst = target->decode(bytes, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root));
    ASSERT_TRUE(succeeded(verify(*root)));
    SmallVector<Store> writes;
    for (Instruction &op : cast<scf::ExecuteRegion>(*root).getRegion().front())
      if (auto store = dyn_cast<Store>(&op))
        writes.push_back(store);
    ASSERT_EQ(writes.size(), 2u);
    EXPECT_EQ(writes.front().getDestination(), target->rsp);
    auto slot = writes.back()
                    .getSource()
                    .getOwner<Load>()
                    .getSource()
                    .getOwner<Deref>();
    EXPECT_EQ(slot.getAddress().getOwner<Load>().getSource(), base);
    if (dest)
      EXPECT_EQ(writes.back().getDestination(), dest);
    else {
      auto ref = writes.back().getDestination().getOwner<Deref>();
      EXPECT_NE(ref.getAddress(), slot.getAddress());
      EXPECT_EQ(ref.getAddress().getOwner<Load>().getSource(), target->rsp);
    }
  };
  check({0x58}, target->rsp, target->rax);
  check({0x8f, 0x04, 0x24}, target->rsp, {});
  check({0xc9}, target->rbp, target->rbp);
  check({0x66, 0xc9}, target->rbp, target->bp);
}

TEST(X86Test, NearCall) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto check = [&](x86::Mode mode, ArrayRef<uint8_t> bytes, unsigned width) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    auto inst = target->decode(bytes, 0x1000);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    auto call = dyn_cast<Call>(*root);
    ASSERT_TRUE(call);
    EXPECT_EQ(call->getNumOperands(), 1u);
    EXPECT_EQ(call->getNumRegions(), 0u);
    EXPECT_EQ(call.getControlFlow().getKind(), ControlFlow::Kind::Call);
    EXPECT_EQ(inst->getControlFlow().getTarget(),
              call.getControlFlow().getTarget());
    EXPECT_EQ(call.getTarget().getType(), b.getIntegerType(width));
    EXPECT_EQ(call.getControlFlow().getTarget(), 0x1000 + bytes.size() - 1);
    EXPECT_EQ(inst->getReturnAddress(),
              b.getIntegerAttr(b.getIntegerType(width), 0x1000 + bytes.size()));
    EXPECT_EQ(inst->getStackAdjustment(), -int32_t(width / 8));
    EXPECT_TRUE(target->getStackPointer().use_empty());
  };
  check(x86::Mode::Long64, {0xe8, 0xff, 0xff, 0xff, 0xff}, 64);
  check(x86::Mode::Legacy32, {0xe8, 0xff, 0xff, 0xff, 0xff}, 32);
  check(x86::Mode::Legacy16, {0xe8, 0xff, 0xff}, 16);
  check(x86::Mode::Legacy32, {0x66, 0xe8, 0xff, 0xff}, 16);
}

TEST(X86Test, IndirectCall) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto check = [&](ArrayRef<uint8_t> bytes, bool memory) {
    auto inst = target->decode(bytes, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    auto call = dyn_cast<Call>(*root);
    ASSERT_TRUE(call);
    EXPECT_FALSE(call.getControlFlow().getTarget());
    EXPECT_EQ(inst->getReturnAddress(), b.getI64IntegerAttr(bytes.size()));
    EXPECT_EQ(inst->getStackAdjustment(), -8);
    Value source = call.getTarget().getOwner<Load>().getSource();
    if (memory)
      source =
          source.getOwner<Deref>().getAddress().getOwner<Load>().getSource();
    EXPECT_EQ(source, memory ? target->rsp : target->rax);
  };
  check({0xff, 0xd0}, false);
  EXPECT_TRUE(target->rsp.use_empty());
  check({0xff, 0x14, 0x24}, true);
  EXPECT_TRUE(target->rsp.hasOneUse());
}

TEST(X86Test, NearReturn) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto check = [&](x86::Mode mode, ArrayRef<uint8_t> bytes,
                   int32_t adjustment) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    auto inst = target->decode(bytes, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    auto ret = dyn_cast<Return>(*root);
    ASSERT_TRUE(ret);
    EXPECT_EQ(ret.getControlFlow().getKind(), ControlFlow::Kind::Return);
    EXPECT_EQ(ret->getNumOperands(), 0u);
    EXPECT_EQ(ret->getNumRegions(), 0u);
    EXPECT_FALSE(ret.getValue());
    std::string text;
    llvm::raw_string_ostream(text) << ret;
    EXPECT_EQ(text, "return");
    EXPECT_FALSE(inst->getReturnAddress());
    EXPECT_EQ(inst->getStackAdjustment(), adjustment);
    EXPECT_TRUE(target->getStackPointer().use_empty());
  };
  check(x86::Mode::Long64, {0xc3}, 8);
  check(x86::Mode::Long64, {0xc2, 0x10, 0x01}, 280);
  check(x86::Mode::Legacy32, {0xc2, 0xff, 0xff}, 65539);
  check(x86::Mode::Legacy32, {0x66, 0xc3}, 2);
  check(x86::Mode::Legacy16, {0xc3}, 2);
}

TEST(X86Test, CarryChain) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  X86::InstructionStream stream(*target);
  auto add = target->decode({0x01, 0xd8}, 0);
  auto adc = target->decode({0x11, 0xd1}, 2);
  auto sbb = target->decode({0x19, 0xc0}, 4);
  ASSERT_TRUE(succeeded(add) && succeeded(adc) && succeeded(sbb));
  auto first = stream.lift(*add, b);
  auto second = stream.lift(*adc, b);
  ASSERT_TRUE(succeeded(first) && succeeded(second));
  auto sum = cast<Store>(*second).getSource().getOwner<AddCarry>();
  ASSERT_TRUE(sum && succeeded(verify(sum)));
  EXPECT_EQ(sum.getCarry().getOwner<ULt>().getLhs(),
            cast<Store>(*first).getSource());
  auto last = stream.lift(*sbb, b);
  ASSERT_TRUE(succeeded(last) && succeeded(verify(*last)));
  auto difference = cast<Store>(*last).getSource().getOwner<SubBorrow>();
  ASSERT_TRUE(difference);
  auto carry = difference.getCarry().getOwner<Or>();
  ASSERT_TRUE(carry);
  EXPECT_EQ(carry.getLhs().getOwner<ULt>().getLhs(), sum.getResult());
  EXPECT_EQ(carry.getRhs().getOwner<And>().getLhs(), sum.getCarry());
  auto borrow = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
  auto zero = stream.getCondition(b, b.getAttr<x86::EqualAttr>());
  ASSERT_TRUE(succeeded(borrow) && succeeded(zero));
  EXPECT_EQ(borrow->getOwner<Or>().getLhs().getOwner<ULt>().getRhs(),
            difference.getRhs());
  EXPECT_EQ(zero->getOwner<Eq>().getLhs(), difference.getResult());
  EXPECT_TRUE(target->rflags.use_empty());
}

TEST(X86Test, IndependentCarryChains) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  X86::InstructionStream stream(*target);
  auto adcx = target->decode({0x66, 0x0f, 0x38, 0xf6, 0xc3}, 0);
  auto adox = target->decode({0xf3, 0x0f, 0x38, 0xf6, 0xca}, 5);
  ASSERT_TRUE(succeeded(adcx) && succeeded(adox));
  auto x = stream.lift(*adcx, b);
  auto o = stream.lift(*adox, b);
  ASSERT_TRUE(succeeded(x) && succeeded(o));
  auto check = [&](FlagConditionAttrInterface predicate, Instruction *writer) {
    auto bit = stream.getCondition(b, predicate);
    ASSERT_TRUE(succeeded(bit));
    auto carry = bit->getOwner<Or>();
    ASSERT_TRUE(carry);
    EXPECT_EQ(carry.getLhs().getOwner<ULt>().getLhs(),
              cast<Store>(writer).getSource());
  };
  check(b.getAttr<x86::BelowAttr>(), *x);
  check(b.getAttr<x86::OverflowAttr>(), *o);
}

TEST(X86Test, BitCountFeatures) {
  BIRContext ctx;
  auto mode = x86::Mode::Long64;
  auto *target = ctx.getOrLoadArchitecture<X86>(mode);
  auto *legacy =
      ctx.getOrLoadArchitecture<X86>(mode, x86::Features{false, false});
  EXPECT_EQ(target, ctx.getOrLoadArchitecture<X86>(mode, x86::Features{}));
  EXPECT_NE(target, legacy);
  auto check = [&](X86 *arch, uint8_t opcode, StringRef expected) {
    auto inst = arch->decode({0xf3, 0x0f, opcode, 0xc3}, 0);
    ASSERT_TRUE(succeeded(inst));
    EXPECT_EQ(inst->getMnemonic(), expected);
  };
  check(target, 0xbd, "LZCNT");
  check(target, 0xbc, "TZCNT");
  check(legacy, 0xbd, "BSR");
  check(legacy, 0xbc, "BSF");
}

TEST(X86Test, BitScan) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *arch = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  for (uint8_t opcode : {0xbc, 0xbd}) {
    X86::InstructionStream stream(*arch);
    auto inst = arch->decode({0x48, 0x0f, opcode, 0x03}, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = stream.lift(*inst, b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    auto select = cast<Store>(*root).getSource().getOwner<Select>();
    ASSERT_TRUE(select.getTrueValue().getOwner<Unknown>());
    Value index = select.getFalseValue();
    if (opcode == 0xbd) {
      auto sub = index.getOwner<Sub>();
      EXPECT_EQ(sub.getLhs().getOwner<Constant>().getValue(),
                b.getI64IntegerAttr(63));
      index = sub.getRhs();
      EXPECT_TRUE(index.getOwner<CountLeadingZeros>());
    } else {
      EXPECT_TRUE(index.getOwner<CountTrailingZeros>());
    }
    auto zero = stream.getCondition(b, b.getAttr<x86::EqualAttr>());
    ASSERT_TRUE(succeeded(zero));
    EXPECT_EQ(zero->getOwner<Eq>().getLhs(), index.getOwner()->getOperand(0));
    EXPECT_TRUE(failed(stream.getCondition(b, b.getAttr<x86::BelowAttr>())));
  }
}

TEST(X86Test, BitCountConditions) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  for (uint8_t opcode : {0xbd, 0xbc, 0xb8}) {
    X86::InstructionStream stream(*target);
    auto inst = target->decode({0xf3, 0x0f, opcode, 0xc3}, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = stream.lift(*inst, b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    Value count = cast<Store>(*root).getSource();
    auto zero = stream.getCondition(b, b.getAttr<x86::EqualAttr>());
    auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
    ASSERT_TRUE(succeeded(zero) && succeeded(carry));
    EXPECT_EQ(zero->getOwner<Eq>().getLhs(), count);
    if (opcode == 0xb8) {
      EXPECT_TRUE(count.getOwner<CtPop>());
      EXPECT_EQ(carry->getOwner<Constant>().getValue(),
                b.getIntegerAttr(b.getI1Type(), 0));
    } else {
      EXPECT_EQ(carry->getOwner<Eq>().getLhs(),
                count.getOwner()->getOperand(0));
      EXPECT_TRUE(failed(stream.getCondition(b, b.getAttr<x86::ParityAttr>())));
    }
    EXPECT_TRUE(target->rflags.use_empty());
  }
}

TEST(X86Test, ShiftConditions) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  X86::InstructionStream stream(*target);
  auto implicit = target->decode({0xd1, 0xe0}, 0);
  auto zero = target->decode({0xc1, 0xe8, 32}, 2);
  auto sign = target->decode({0x48, 0xc1, 0xf8, 65}, 5);
  ASSERT_TRUE(succeeded(implicit) && succeeded(zero) && succeeded(sign));
  auto left = stream.lift(*implicit, b);
  ASSERT_TRUE(succeeded(left) && succeeded(verify(*left)));
  auto shift = cast<Store>(*left).getSource().getOwner<Shl>();
  EXPECT_EQ(shift.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(1));
  auto carry = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
  ASSERT_TRUE(succeeded(carry));
  EXPECT_EQ(carry->getOwner<SLt>().getLhs().getOwner<Shl>().getLhs(),
            shift.getLhs());
  auto right = stream.lift(*zero, b);
  ASSERT_TRUE(succeeded(right) && succeeded(verify(*right)));
  EXPECT_FALSE(cast<Store>(*right).getSource().getOwner<LShr>().getFlagsAttr());
  auto preserved = stream.getCondition(b, b.getAttr<x86::BelowAttr>());
  ASSERT_TRUE(succeeded(preserved));
  EXPECT_EQ(*preserved, *carry);

  auto arithmetic = stream.lift(*sign, b);
  ASSERT_TRUE(succeeded(arithmetic) && succeeded(verify(*arithmetic)));
  auto ashr = cast<Store>(*arithmetic).getSource().getOwner<AShr>();
  EXPECT_EQ(ashr.getRhs().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(1));
  auto overflow = stream.getCondition(b, b.getAttr<x86::OverflowAttr>());
  ASSERT_TRUE(succeeded(overflow));
  EXPECT_EQ(overflow->getOwner<Constant>().getValue(),
            b.getIntegerAttr(b.getI1Type(), 0));
}

TEST(X86Test, VariableShiftConditions) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto cmp = target->decode({0x39, 0xd8}, 0);
  auto shr = target->decode({0xd3, 0xe8}, 2);
  auto jz = target->decode({0x74, 0xfa}, 4);
  ASSERT_TRUE(succeeded(cmp) && succeeded(shr) && succeeded(jz));
  X86::InstructionStream stream(*target);
  auto before = stream.lift(*cmp, b);
  auto root = stream.lift(*shr, b);
  ASSERT_TRUE(succeeded(before) && succeeded(root) && succeeded(verify(*root)));
  auto shift = cast<Store>(*root).getSource().getOwner<LShr>();
  ASSERT_TRUE(shift && shift.getFlagsAttr().isConditional());
  EXPECT_TRUE(shift.getResult().hasOneUse());
  auto count = shift.getRhs().getOwner<And>();
  EXPECT_EQ(
      count.getLhs().getOwner<ZExt>().getInput().getOwner<Load>().getSource(),
      target->cl);
  auto branch = stream.lift(*jz, b);
  ASSERT_TRUE(succeeded(branch) && succeeded(verify(*branch)));
  auto condition = cast<scf::If>(*branch).getCondition().getOwner<Select>();
  ASSERT_TRUE(condition);
  EXPECT_EQ(condition.getCondition().getOwner<Eq>().getLhs(), shift.getRhs());
  EXPECT_EQ(condition.getTrueValue().getOwner<Eq>().getLhs(),
            cast<Sub>(*before).getLhs());
  EXPECT_EQ(condition.getFalseValue().getOwner<Eq>().getLhs(),
            shift.getResult());
  EXPECT_TRUE(target->rflags.use_empty());
  auto overflow = stream.getCondition(b, b.getAttr<x86::OverflowAttr>());
  ASSERT_TRUE(succeeded(overflow));
  auto defined =
      overflow->getOwner<Select>().getFalseValue().getOwner<Select>();
  ASSERT_TRUE(defined);
  EXPECT_TRUE(defined.getFalseValue().getOwner<Unknown>());
}

TEST(X86Test, BMI2Shift) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  for (uint8_t prefix : {0xb5, 0xb6, 0xb7}) {
    auto inst = target->decode({0x62, 0x52, prefix, 8, 0xf7, 0xdf}, 0);
    ASSERT_TRUE(succeeded(inst));
    auto root = inst->lift(b);
    ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
    Instruction *shift = cast<Store>(*root).getSource().getOwner();
    EXPECT_FALSE(cast<FlagsInterface>(shift).getFlagsAttr());
    auto count = shift->getOperand(1).getOwner<And>();
    EXPECT_EQ(count.getRhs().getOwner<Constant>().getValue(),
              b.getI64IntegerAttr(63));
  }
  auto rorx = target->decode({0x62, 0x53, 0xff, 8, 0xf0, 0xf9, 0x7b}, 0);
  ASSERT_TRUE(succeeded(rorx));
  auto root = rorx->lift(b);
  ASSERT_TRUE(succeeded(root) && succeeded(verify(*root)));
  auto rotate = cast<Store>(*root).getSource().getOwner<Or>();
  auto count = rotate.getRhs().getOwner<LShr>().getRhs();
  EXPECT_EQ(count.getOwner<Constant>().getValue(), b.getI64IntegerAttr(59));
}

TEST(X86Test, CounterJump) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto branch = target->decode({0x67, 0xe3, 0x05}, 0x1000);
  ASSERT_TRUE(succeeded(branch));
  auto result = branch->lift(b);
  ASSERT_TRUE(succeeded(result));
  ASSERT_TRUE(succeeded(verify(*result)));
  auto jump = cast<scf::If>(*result);
  auto eq = jump.getCondition().getOwner<Eq>();
  EXPECT_EQ(eq.getLhs().getOwner<Load>().getSource(), target->ecx);
  EXPECT_EQ(eq.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(0));
  EXPECT_EQ(jump.getControlFlow().getTarget(), 0x1008u);
}

TEST(X86Test, DecodeFailure) {
  BIRContext ctx;
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  SmallVector<Diagnostic> messages;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { messages.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(target->decode({0x0f}, 42)));
  EXPECT_TRUE(failed(target->decode({}, 43)));
  ASSERT_EQ(messages.size(), 2u);
  EXPECT_EQ(messages.front().getLocation(), ByteRangeLoc::get(&ctx, 42, 1));
  EXPECT_NE(messages.front().str().find("BUFFER_TOO_SHORT"), std::string::npos);
}

TEST(X86Test, StackPointerAdjustment) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *x86 = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  Value esp = x86->esp;
  auto update = b.store(esp, esp + 4);
  EXPECT_TRUE(succeeded(verify(update)));
  EXPECT_EQ(esp.getType(), b.getI32Type());
  EXPECT_EQ(x86->rsp.getType(), b.getI64Type());
  std::string text;
  llvm::raw_string_ostream os(text);
  os << update;
  EXPECT_EQ(text, "esp = esp + 4");
}

TEST(X86Test, CPUID) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value leaf = b.constant(b.getI32Type(), 1);
  Value subleaf = b.constant(b.getI32Type(), 0);
  auto cpuid = x86::CPUID::create(b, leaf, subleaf);
  ASSERT_TRUE(succeeded(verify(cpuid)));
  EXPECT_EQ(cpuid.getLeaf(), leaf);
  EXPECT_EQ(cpuid.getSubleaf(), subleaf);
  auto effects = dyn_cast<MemoryEffectOpInterface>(cpuid.getInstruction());
  ASSERT_TRUE(effects);
  EXPECT_TRUE(effects.hasNoEffect());
  EXPECT_EQ(ctx.getLoadedArchitecture<X86>(x86::Mode::Long64), nullptr);
  auto *x86 = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto write = b.store(x86->ecx, cpuid.getEcx());
  EXPECT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getSource().getOwner(), cpuid.getInstruction());
  EXPECT_EQ(write.getSource(), cpuid.getResult(2));
  EXPECT_TRUE(cpuid.getEax().use_empty());
  EXPECT_TRUE(cpuid.getEbx().use_empty());
  EXPECT_TRUE(cpuid.getEdx().use_empty());
}

TEST(X86Test, PrintCPUID) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto cpuid = x86::CPUID::create(b, b.load(target->eax), b.load(target->ecx));
  auto write = b.store(target->ecx, cpuid.getEcx());
  std::string text;
  llvm::raw_string_ostream os(text);
  os << write;
  EXPECT_EQ(text, "ecx = x86.cpuid(load(eax), load(ecx))#2");
  text.clear();
  cpuid->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_EQ(text, R"("x86.cpuid"("load"(eax) : (i32) -> i32, )"
                  R"("load"(ecx) : (i32) -> i32) : )"
                  "(i32, i32) -> (i32, i32, i32, i32)");
}

TEST(X86Test, VerifyCPUID) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value leaf = b.unknown(b.getI32Type());
  Value subleaf = b.unknown(b.getI32Type());
  Value wide = b.unknown(b.getI64Type());
  SmallVector<Diagnostic> messages;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { messages.push_back(std::move(diag)); });

  auto check = [&](x86::CPUID cpuid, const Twine &slot, Type type) {
    messages.clear();
    ASSERT_TRUE(failed(verify(cpuid)));
    ASSERT_EQ(messages.size(), 1u);
    auto &diag = messages.front();
    EXPECT_TRUE(StringRef(diag.str()).contains(slot.str()));
    EXPECT_EQ(diag.getArguments().back().getAsType(), type);
  };

  for (unsigned i = 0; i != 2; ++i) {
    auto cpuid = x86::CPUID::create(b, leaf, subleaf);
    cpuid->setOperand(i, wide);
    check(cpuid, "operand #" + Twine(i), wide.getType());
  }

  for (unsigned i = 0; i != 4; ++i) {
    auto cpuid = x86::CPUID::create(b, leaf, subleaf);
    cpuid->getResult(i).setType(b.getI8Type());
    check(cpuid, "result #" + Twine(i), b.getI8Type());
  }
}

TEST(X86Test, LiftCPUID) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto decoded = target->decode({0x0f, 0xa2}, 0x1000);
  ASSERT_TRUE(succeeded(decoded));
  auto lifted = decoded->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto cpuid = cast<x86::CPUID>(*lifted);
  EXPECT_EQ(cpuid.getLeaf().getOwner<Load>().getSource(), target->eax);
  EXPECT_EQ(cpuid.getSubleaf().getOwner<Load>().getSource(), target->ecx);
  EXPECT_TRUE(cast<MemoryEffectOpInterface>(*lifted).hasNoEffect());
  EXPECT_EQ(cpuid.getLoc(), decoded->loc);
}

TEST(X86Test, DecodedFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto inc = target->decode({0xff, 0xc0}, 0);
  auto adc = target->decode({0x83, 0xd0, 1}, 2);
  auto branch = target->decode({0x74, 2}, 5);
  auto logical = target->decode({0x31, 0xc0}, 7);
  auto nop = target->decode({0x90}, 9);
  ASSERT_TRUE(succeeded(inc) && succeeded(adc) && succeeded(branch) &&
              succeeded(logical) && succeeded(nop));

  auto cf = x86::CFAttr::get(&ctx);
  auto zf = x86::ZFAttr::get(&ctx);
  auto lifted = inc->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto sum = cast<Store>(*lifted).getSource().getOwner<Add>();
  ASSERT_TRUE(sum);
  auto flags = cast<FlagsInterface>(sum.getInstruction());
  EXPECT_FALSE(llvm::is_contained(flags.getWrittenFlags(), cf));
  EXPECT_TRUE(llvm::is_contained(flags.getWrittenFlags(), zf));
  EXPECT_TRUE(failed(flags.materializeCondition(b, x86::BelowAttr::get(&ctx))));
  EXPECT_TRUE(
      succeeded(flags.materializeCondition(b, x86::EqualAttr::get(&ctx))));
  EXPECT_TRUE(llvm::is_contained(adc->getFlags().getReadFlags(), cf));
  EXPECT_TRUE(llvm::is_contained(branch->getFlags().getReadFlags(), zf));
  EXPECT_TRUE(llvm::is_contained(logical->getFlags().getUndefinedFlags(),
                                 x86::AFAttr::get(&ctx)));
  EXPECT_FALSE(nop->getFlags());
}

TEST(X86Test, IncrementPreservesCarry) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto add = target->decode({0x83, 0xc0, 1}, 0);
  auto inc = target->decode({0xff, 0xc0}, 3);
  ASSERT_TRUE(succeeded(add) && succeeded(inc));
  auto first = add->lift(b);
  auto second = inc->lift(b);
  ASSERT_TRUE(succeeded(first) && succeeded(second));
  Instruction *roots[] = {*first, *second};
  auto cf = findReachingFlagWrite(roots, x86::CFAttr::get(&ctx));
  auto zf = findReachingFlagWrite(roots, x86::ZFAttr::get(&ctx));
  ASSERT_TRUE(cf && zf);
  EXPECT_EQ(cf.getInstruction(), cast<Store>(*first).getSource().getOwner());
  EXPECT_EQ(zf.getInstruction(), cast<Store>(*second).getSource().getOwner());
  EXPECT_TRUE(isa<Add>(cf.getInstruction()));
  EXPECT_TRUE(isa<Add>(zf.getInstruction()));
  EXPECT_TRUE(succeeded(cf.materializeCondition(b, x86::BelowAttr::get(&ctx))));
  EXPECT_FALSE(findReachingFlagWrite({*second}, x86::CFAttr::get(&ctx)));
}

TEST(X86Test, IndeterminateFlagWrites) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto cf = x86::CFAttr::get(&ctx);
  auto write = b.add(x, 1, x86::FlagsAttr::get(&ctx, {}, {cf}, {}, false));
  auto maybe = b.add(x, 1, x86::FlagsAttr::get(&ctx, {}, {cf}, {}, true));
  auto undef = b.add(x, 1, x86::FlagsAttr::get(&ctx, {}, {cf}, {cf}, false));
  EXPECT_TRUE(findReachingFlagWrite({write}, cf));
  EXPECT_FALSE(findReachingFlagWrite({write, maybe}, cf));
  EXPECT_FALSE(findReachingFlagWrite({write, undef}, cf));
  EXPECT_TRUE(findReachingFlagWrite({undef, write}, cf));
  auto next = b.add(write, 1, write.getFlagsAttr());
  ASSERT_TRUE(findReachingFlagWrite({next}, cf));
  EXPECT_EQ(findReachingFlagWrite({next}, cf).getInstruction(),
            next.getInstruction());
  auto other = b.add(x, 2, write.getFlagsAttr());
  EXPECT_FALSE(findReachingFlagWrite({b.add(next, other)}, cf));

  Instruction *nested = nullptr;
  auto branch = scf::If::create(
      b, b.unknown(b.getI1Type()), [&](OpBuilder &body, Location) {
        nested = body.add(x, 1, x86::FlagsAttr::get(&ctx, {}, {cf}, {}, false));
      });
  ASSERT_TRUE(succeeded(verify(branch)));
  EXPECT_FALSE(findReachingFlagWrite({write, branch}, cf));
  ASSERT_NE(nested, nullptr);
  EXPECT_TRUE(findReachingFlagWrite({nested}, cf));
}

TEST(X86Test, WriteFlagsOnArithmeticOnly) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *x86 = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto add = x86->decode({0x83, 0xc4, 4}, 0x1000);
  ASSERT_TRUE(succeeded(add));
  auto lifted = add->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto write = cast<Store>(*lifted);
  auto sum = write.getSource().getOwner<Add>();
  ASSERT_TRUE(sum);
  EXPECT_EQ(sum.getLoc(), add->loc);
  EXPECT_EQ(sum.getLhs().getOwner()->getLoc(), add->loc);
  EXPECT_EQ(sum.getRhs().getOwner()->getLoc(), add->loc);
  EXPECT_EQ(write.getLoc(), add->loc);
  std::string pretty;
  llvm::raw_string_ostream(pretty) << write;
  EXPECT_EQ(pretty, ("esp = (load(esp) + 4" + arithmeticFlags + ")").str());
  ASSERT_TRUE(succeeded(verify(write)));
  EXPECT_EQ(write.getSource().getOwner<Add>().getFlagsAttr(), add->getFlags());
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), x86->esp);
  EXPECT_FALSE(write->hasAttr("flags"));
  EXPECT_EQ(b.sub(x86->esp, 4, add->getFlags()).getFlagsAttr(),
            sum.getFlagsAttr());

  std::string text;
  llvm::raw_string_ostream os(text);
  write->print(os, OpPrintingFlags().printGenericOpForm());
  EXPECT_NE(text.find("{flags = #x86.flags<read = [], written = [#x86.cf"),
            std::string::npos);
}

TEST(X86Test, LiftOperands) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto mov = target->decode({0x48, 0x89, 0xd8}, 0);
  auto sub = target->decode({0x48, 0x83, 0xe8, 0xff}, 3);
  auto dec = target->decode({0xfe, 0xcc}, 7);
  ASSERT_TRUE(succeeded(mov) && succeeded(sub) && succeeded(dec));

  auto copy = mov->lift(b);
  ASSERT_TRUE(succeeded(copy));
  auto store = cast<Store>(*copy);
  EXPECT_EQ(store.getDestination(), target->rax);
  EXPECT_EQ(store.getSource().getOwner<Load>().getSource(), target->rbx);

  auto update = sub->lift(b);
  ASSERT_TRUE(succeeded(update));
  auto difference = cast<Store>(*update).getSource().getOwner<Sub>();
  ASSERT_TRUE(difference);
  EXPECT_EQ(difference.getRhs().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(-1));

  auto narrow = target->decode({0x83, 0xc0, 0xff}, 9);
  ASSERT_TRUE(succeeded(narrow));
  auto add = narrow->lift(b);
  ASSERT_TRUE(succeeded(add));
  auto sum = cast<Store>(*add).getSource().getOwner<Add>();
  ASSERT_TRUE(sum);
  EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(),
            b.getI32IntegerAttr(-1));

  auto decrement = dec->lift(b);
  ASSERT_TRUE(succeeded(decrement));
  EXPECT_EQ(cast<Store>(*decrement).getDestination(), target->ah);
  EXPECT_TRUE(succeeded(verify(*decrement)));
}

TEST(X86Test, LiftIndependentDestination) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // APX add edx, ecx, 123 with and without flag writes.
  for (uint8_t control : {0x18, 0x1c}) {
    auto add = target->decode({0x62, 0xf4, 0x6c, control, 0x83, 0xc1, 0x7b}, 0);
    ASSERT_TRUE(succeeded(add));
    auto lifted = add->lift(b);
    ASSERT_TRUE(succeeded(lifted));
    ASSERT_TRUE(succeeded(verify(*lifted)));
    auto store = cast<Store>(*lifted);
    EXPECT_EQ(store.getDestination(), target->edx);
    auto sum = store.getSource().getOwner<Add>();
    ASSERT_TRUE(sum);
    EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), target->ecx);
    EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(),
              b.getI32IntegerAttr(123));
    auto flags = cast<FlagsInterface>(sum.getInstruction());
    EXPECT_EQ(flags.getWrittenFlags().empty(), control == 0x1c);
  }
}

TEST(X86Test, LiftImplicitAccumulator) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto add = target->decode({0x04, 0xff}, 0x200);
  ASSERT_TRUE(succeeded(add));
  auto lifted = add->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto store = cast<Store>(*lifted);
  EXPECT_EQ(store.getDestination(), target->al);
  auto sum = store.getSource().getOwner<Add>();
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), target->al);
  EXPECT_EQ(sum.getRhs().getOwner<Constant>().getValue(),
            b.getI8IntegerAttr(-1));
}

TEST(X86Test, LiftReadModifyWrite) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // add dword ptr [rax], 4
  auto add = target->decode({0x83, 0x00, 4}, 0x1000);
  ASSERT_TRUE(succeeded(add));
  auto lifted = add->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto store = cast<Store>(*lifted);
  auto ref = store.getDestination().getOwner<Deref>();
  ASSERT_TRUE(ref);
  EXPECT_EQ(ref.getType().getElementType(), b.getI32Type());
  EXPECT_EQ(ref.getAddress().getType(), b.getI64Type());
  EXPECT_EQ(ref.getAddress().getOwner<Load>().getSource(), target->rax);
  EXPECT_EQ(ref.getLoc(), add->loc);
  auto sum = store.getSource().getOwner<Add>();
  ASSERT_TRUE(sum);
  EXPECT_EQ(sum.getFlagsAttr(), add->getFlags());
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), ref.getResult());
  EXPECT_TRUE(ref.getResult().hasNUses(2));
  EXPECT_TRUE(target->rax.hasOneUse());
  std::string text;
  llvm::raw_string_ostream os(text);
  os << store;
  EXPECT_EQ(text, ("[load(rax)] : i32 = (load([load(rax)] : i32) + 4" +
                   arithmeticFlags + ")")
                      .str());
}

TEST(X86Test, ReuseMemoryReadForFlags) {
  BIRContext ctx;
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto add = target->decode({0x83, 0x00, 4}, 0x40);
  ASSERT_TRUE(succeeded(add));
  auto consumer = ByteRangeLoc::get(&ctx, 0x43, 2);
  ImplicitLocOpBuilder b(consumer);
  auto lifted = add->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto store = cast<Store>(*lifted);
  auto sum = store.getSource().getOwner<Add>();
  auto flags = cast<FlagsInterface>(sum.getInstruction());
  auto carry = flags.materializeCondition(b, x86::BelowAttr::get(&ctx));
  auto zero = flags.materializeCondition(b, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(carry) && succeeded(zero));

  auto ult = carry->getOwner<ULt>();
  EXPECT_EQ(ult.getLhs(), sum.getResult());
  EXPECT_EQ(ult.getRhs(), sum.getLhs());
  EXPECT_EQ(ult.getLoc(), add->loc);
  auto eq = zero->getOwner<Eq>();
  EXPECT_EQ(eq.getLhs(), sum.getResult());
  EXPECT_EQ(eq.getLoc(), add->loc);
  EXPECT_EQ(eq.getRhs().getOwner()->getLoc(), add->loc);
  EXPECT_TRUE(store.getDestination().hasNUses(2));
  EXPECT_EQ(b.getLoc(), consumer);
}

TEST(X86Test, LiftMemoryOperands) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto check = [&](ArrayRef<uint8_t> bytes, StringRef expected) {
    auto inst = target->decode(bytes, 0x40);
    ASSERT_TRUE(succeeded(inst));
    auto lifted = inst->lift(b);
    ASSERT_TRUE(succeeded(lifted)) << inst->getText();
    ASSERT_TRUE(succeeded(verify(*lifted)));
    std::string text;
    llvm::raw_string_ostream os(text);
    (*lifted)->print(os);
    EXPECT_EQ(text, expected) << inst->getText();
  };

  check({0x89, 0x03}, "[load(rbx)] : i32 = load(eax)");
  check({0x03, 0x03},
        ("eax = (load(eax) + load([load(rbx)] : i32)" + arithmeticFlags + ")")
            .str());
  check({0x83, 0x3b, 4},
        ("(load([load(rbx)] : i32) - 4" + arithmeticFlags + ")").str());
  check({0xff, 0x03},
        "[load(rbx)] : i32 = (load([load(rbx)] : i32) + 1 "
        "{flags = #x86.flags<read = [], written = [#x86.pf, #x86.af, #x86.zf, "
        "#x86.sf, #x86.of], undefined = []>})");
  check({0x62, 0xd4, 0x74, 0x18, 0x83, 0x84, 0x80, 0x23, 1, 0, 0, 0x7b},
        ("ecx = (load([load(r8) + load(rax) * 4 + 291] : i32) + 123" +
         arithmeticFlags + ")")
            .str());
}

TEST(X86Test, LiftAddress) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // mov edx, [rbx + rcx * 4 - 8]
  auto mov = target->decode({0x8b, 0x54, 0x8b, 0xf8}, 0);
  ASSERT_TRUE(succeeded(mov));
  auto lifted = mov->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto store = cast<Store>(*lifted);
  std::string text;
  llvm::raw_string_ostream os(text);
  os << store;
  EXPECT_EQ(text, "edx = load([load(rbx) + load(rcx) * 4 - 8] : i32)");
  auto address = store.getSource()
                     .getOwner<Load>()
                     .getSource()
                     .getOwner<Deref>()
                     .getAddress();
  auto baseAndIndex = address.getOwner<Sub>().getLhs().getOwner<Add>();
  ASSERT_TRUE(baseAndIndex);
  EXPECT_FALSE(baseAndIndex.getFlagsAttr());
  EXPECT_FALSE(address.getOwner<Sub>().getFlagsAttr());
}

TEST(X86Test, LinearAddressType) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  using x86::Mode;
  for (auto mode : {Mode::Real16, Mode::Real32, Mode::Legacy16, Mode::Legacy32,
                    Mode::Compat16, Mode::Compat32}) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    EXPECT_EQ(target->getLinearAddressType(), b.getI32Type());
    EXPECT_EQ(target->ssbase.getType(), b.getI32Type());
    EXPECT_EQ(target->fsbase.getType(), b.getI32Type());
  }

  auto *target = ctx.getOrLoadArchitecture<X86>(Mode::Long64);
  EXPECT_EQ(target->getLinearAddressType(), b.getI64Type());
  EXPECT_FALSE(target->ssbase);
  EXPECT_EQ(target->fsbase.getType(), b.getI64Type());
}

TEST(X86Test, LiftSegmentedAddress) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // mov edx, fs:[eax + 4]
  auto mov = target->decode({0x64, 0x67, 0x8b, 0x50, 4}, 0x10);
  ASSERT_TRUE(succeeded(mov));
  auto lifted = mov->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto load = cast<Store>(*lifted).getSource().getOwner<Load>();
  auto ref = load.getSource().getOwner<Deref>();
  auto address = ref.getAddress().getOwner<Add>();
  ASSERT_TRUE(address);
  EXPECT_EQ(address.getLhs().getOwner<Load>().getSource(), target->fsbase);
  auto offset = address.getRhs().getOwner<ZExt>();
  ASSERT_TRUE(offset);
  EXPECT_EQ(offset.getInput().getType(), b.getI32Type());
  EXPECT_EQ(offset.getType(), b.getI64Type());
  EXPECT_TRUE(offset.getInput().getOwner<Add>());

  auto *legacy = ctx.getOrLoadArchitecture<X86>(x86::Mode::Legacy16);
  // mov [bp + si], ax
  auto write = legacy->decode({0x89, 0x02}, 0x20);
  ASSERT_TRUE(succeeded(write));
  auto result = write->lift(b);
  ASSERT_TRUE(succeeded(result));
  ASSERT_TRUE(succeeded(verify(*result)));
  auto store = cast<Store>(*result);
  EXPECT_EQ(store.getSource().getOwner<Load>().getSource(), legacy->ax);
  auto dest = store.getDestination().getOwner<Deref>();
  EXPECT_EQ(dest.getType().getElementType(), b.getI16Type());
  auto linear = dest.getAddress().getOwner<Add>();
  ASSERT_TRUE(linear);
  EXPECT_EQ(linear.getLhs().getOwner<Load>().getSource(), legacy->ssbase);
  EXPECT_EQ(linear.getType(), b.getI32Type());
}

TEST(X86Test, LiftIndirectJump) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // jmp qword ptr [rip - 8]
  auto branch = target->decode({0xff, 0x25, 0xf8, 0xff, 0xff, 0xff}, 0x1000);
  ASSERT_TRUE(succeeded(branch));
  auto lifted = branch->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  ASSERT_TRUE(succeeded(verify(*lifted)));
  auto jump = cast<Jump>(*lifted);
  EXPECT_FALSE(jump.getControlFlow().getTarget());
  auto ref = jump.getTarget().getOwner<Load>().getSource().getOwner<Deref>();
  ASSERT_TRUE(ref);
  EXPECT_EQ(ref.getAddress().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(0xffe));
}

TEST(X86Test, LiftFailure) {
  BIRContext ctx, other;
  OpBuilder b(&ctx), foreign(&other);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto add = target->decode({0x83, 0xc4, 4}, 0x1000);
  // MOV a segment selector to memory is not a general-purpose register move.
  auto memory = target->decode({0x8c, 0x18}, 0x1003);
  ASSERT_TRUE(succeeded(add) && succeeded(memory));
  SmallVector<Diagnostic> messages;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { messages.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(add->lift(foreign)));
  EXPECT_TRUE(failed(memory->lift(b)));
  EXPECT_TRUE(target->esp.use_empty());
  EXPECT_TRUE(target->rax.use_empty());
  ASSERT_EQ(messages.size(), 2u);
  EXPECT_EQ(messages.front().getLocation(), add->loc);
  EXPECT_EQ(messages.back().getLocation(), memory->loc);
  EXPECT_EQ(messages.back().str(), "cannot lift register DS");
}

TEST(X86Test, UnsupportedForm) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto inst = target->decode({0x0f, 0xae, 0x20}, 0x40);
  ASSERT_TRUE(succeeded(inst));
  SmallVector<Diagnostic> messages;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { messages.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(inst->lift(b)));
  EXPECT_TRUE(target->rax.use_empty());
  EXPECT_TRUE(target->eax.use_empty());
  ASSERT_EQ(messages.size(), 1u);
  EXPECT_EQ(messages.front().getLocation(), inst->loc);
  EXPECT_EQ(messages.front().str(),
            ("cannot lift " + inst->getIFormName()).str());
}

TEST(X86Test, LogicalFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto inst = target->decode({0x85, 0xd8}, 0);
  ASSERT_TRUE(succeeded(inst));
  auto result = inst->lift(b);
  ASSERT_TRUE(succeeded(result));
  auto test = cast<And>(*result);
  ASSERT_TRUE(succeeded(verify(test)));
  auto flags = cast<FlagsInterface>(*result);
  auto zero = flags.materializeCondition(b, x86::EqualAttr::get(&ctx));
  auto carry = flags.materializeCondition(b, x86::BelowAttr::get(&ctx));
  ASSERT_TRUE(succeeded(zero) && succeeded(carry));
  EXPECT_EQ(zero->getOwner<Eq>().getLhs(), test.getResult());
  EXPECT_TRUE(cast<IntegerAttr>(carry->getOwner<Constant>().getValue())
                  .getValue()
                  .isZero());

  auto update = target->decode({0x31, 0x00}, 0);
  ASSERT_TRUE(succeeded(update));
  auto lifted = update->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto store = cast<Store>(*lifted);
  EXPECT_EQ(
      store.getSource().getOwner<Xor>().getLhs().getOwner<Load>().getSource(),
      store.getDestination());
  ASSERT_TRUE(succeeded(verify(store)));
}

TEST(X86Test, DeferCompareUntilUse) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  Location site = ByteRangeLoc::get(&ctx, 0x40, 3);
  auto decoded = target->decode({0x83, 0xf8, 4}, 0x40);
  ASSERT_TRUE(succeeded(decoded));
  auto lifted = decoded->lift(b);
  ASSERT_TRUE(succeeded(lifted));
  auto cmp = cast<Sub>(*lifted);
  Value lhs = cmp.getLhs(), rhs = cmp.getRhs();
  EXPECT_EQ(lhs.getOwner<Load>().getSource(), target->eax);
  EXPECT_EQ(rhs.getOwner<Constant>().getValue(), b.getI32IntegerAttr(4));
  ASSERT_TRUE(succeeded(verify(cmp)));
  EXPECT_TRUE(cmp->use_empty());
  auto flags = dyn_cast<FlagsInterface>(cmp.getInstruction());
  ASSERT_TRUE(flags);
  Attribute expected[] = {x86::CFAttr::get(&ctx), x86::PFAttr::get(&ctx),
                          x86::AFAttr::get(&ctx), x86::ZFAttr::get(&ctx),
                          x86::SFAttr::get(&ctx), x86::OFAttr::get(&ctx)};
  EXPECT_EQ(flags.getWrittenFlags(), ArrayRef<Attribute>(expected));
  EXPECT_TRUE(lhs.hasOneUse());
  EXPECT_TRUE(rhs.hasOneUse());

  auto less = flags.materializeCondition(b, x86::LessAttr::get(&ctx));
  ASSERT_TRUE(succeeded(less));
  auto slt = less->getOwner<SLt>();
  ASSERT_TRUE(slt);
  EXPECT_EQ(slt.getLhs(), lhs);
  EXPECT_EQ(slt.getRhs(), rhs);
  EXPECT_EQ(slt.getLoc(), site);
  EXPECT_EQ(slt.getType(), b.getI1Type());

  auto below = flags.materializeCondition(b, x86::BelowAttr::get(&ctx));
  ASSERT_TRUE(succeeded(below));
  EXPECT_TRUE(below->getOwner<ULt>());
  auto sub = b.sub(lhs, rhs, decoded->getFlags());
  EXPECT_EQ(sub.getFlagsAttr(), cmp.getFlagsAttr());
  auto equal = cast<FlagsInterface>(sub.getInstruction())
                   .materializeCondition(b, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(equal));
  EXPECT_TRUE(equal->getOwner<Eq>());
  auto write = b.store(target->eax, sub);
  EXPECT_EQ(write.getSource().getOwner(), sub.getInstruction());
  EXPECT_TRUE(cmp->use_empty());
}

TEST(X86Test, ReuseExplicitOperandsForFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto decoded = target->decode({0x39, 0xd8}, 0x40);
  ASSERT_TRUE(succeeded(decoded));
  auto cmp = Sub::create(b, target->eax, target->ebx, decoded->getFlags());
  auto flags = cast<FlagsInterface>(cmp.getInstruction());
  auto equal = flags.materializeCondition(b, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(equal));
  auto eq = equal->getOwner<Eq>();
  EXPECT_EQ(eq.getLhs(), cmp.getLhs());
  EXPECT_EQ(eq.getRhs(), cmp.getRhs());
}

TEST(X86Test, AdditionFlags) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  Value lhs = b.constant(b.getI8Type(), 255);
  Value rhs = b.constant(b.getI8Type(), 1);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto decoded = target->decode({0x04, 1}, 0x40);
  ASSERT_TRUE(succeeded(decoded));
  auto add = b.add(lhs, rhs, decoded->getFlags());
  ASSERT_TRUE(succeeded(verify(add)));
  auto flags = cast<FlagsInterface>(add.getInstruction());
  EXPECT_TRUE(add->use_empty());
  auto less = flags.materializeCondition(b, x86::LessAttr::get(&ctx));
  ASSERT_TRUE(succeeded(less));
  EXPECT_TRUE(less->getOwner<Xor>());
  auto carry = flags.materializeCondition(b, x86::BelowAttr::get(&ctx));
  ASSERT_TRUE(succeeded(carry));
  auto ult = carry->getOwner<ULt>();
  ASSERT_TRUE(ult);
  EXPECT_EQ(ult.getLhs(), add.getResult());
  EXPECT_EQ(ult.getRhs(), lhs);

  auto zero = flags.materializeCondition(b, x86::EqualAttr::get(&ctx));
  ASSERT_TRUE(succeeded(zero));
  auto eq = zero->getOwner<Eq>();
  ASSERT_TRUE(eq);
  EXPECT_EQ(eq.getLhs(), add.getResult());
  EXPECT_EQ(eq.getRhs().getOwner<Constant>().getValue(), b.getI8IntegerAttr(0));
  EXPECT_TRUE(succeeded(verify(eq)));

  auto plain = b.add(lhs, rhs);
  EXPECT_FALSE(plain.getFlags());
  EXPECT_TRUE(failed(cast<FlagsInterface>(plain.getInstruction())
                         .materializeCondition(b, x86::EqualAttr::get(&ctx))));
}

TEST(X86Test, RejectUnrelatedFlags) {
  BIRContext ctx, other;
  OpBuilder b(&ctx);
  Value x = b.unknown(b.getI32Type());
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto decoded = target->decode({0x39, 0xc0}, 0);
  ASSERT_TRUE(succeeded(decoded));
  auto cmp = b.sub(x, x, decoded->getFlags());
  auto flags = cmp.getFlagsAttr();
  EXPECT_FALSE(flags.supportsProducer(nullptr));
  EXPECT_FALSE(flags.supportsProducer(b.load(x)));
  EXPECT_TRUE(flags.supportsProducer(cmp));
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, cmp, x86::EqualAttr::get(&other))));
  EXPECT_TRUE(failed(
      flags.materializeCondition(b, b.add(x, 1), x86::EqualAttr::get(&ctx))));
  SmallVector<Diagnostic> errors;
  ScopedDiagnosticHandler handler(
      &ctx, [&](Diagnostic &diag) { errors.push_back(std::move(diag)); });
  EXPECT_TRUE(failed(verify(b.mul(x, x, flags))));
  Value bit = b.unknown(b.getI1Type());
  EXPECT_TRUE(failed(verify(b.sub(bit, bit, flags))));
  cmp.removeFlagsAttr();
  EXPECT_TRUE(
      failed(flags.materializeCondition(b, cmp, x86::EqualAttr::get(&ctx))));
  EXPECT_EQ(errors.size(), 2u);
}

TEST(X86Test, EffectiveAddress) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  // lea eax, fs:[rbx + 4*rcx - 8]
  auto inst = target->decode({0x64, 0x8d, 0x44, 0x8b, 0xf8}, 0);
  ASSERT_TRUE(succeeded(inst));
  auto result = inst->lift(b);
  ASSERT_TRUE(succeeded(result));
  ASSERT_TRUE(succeeded(verify(*result)));
  auto store = cast<Store>(*result);
  EXPECT_EQ(store.getDestination(), target->eax);
  auto offset = store.getSource().getOwner<Trunc>().getInput().getOwner<Sub>();
  EXPECT_EQ(offset.getType(), b.getI64Type());
  EXPECT_EQ(offset.getRhs().getOwner<Constant>().getValue(),
            b.getI64IntegerAttr(8));
  auto sum = offset.getLhs().getOwner<Add>();
  EXPECT_EQ(sum.getLhs().getOwner<Load>().getSource(), target->rbx);
  EXPECT_EQ(sum.getRhs().getOwner<Mul>().getLhs().getOwner<Load>().getSource(),
            target->rcx);
  EXPECT_TRUE(target->fsbase.use_empty());
}

TEST(X86Test, ExtendAccumulator) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto check = [&](ArrayRef<uint8_t> bytes, Value dest, Value src) {
    auto inst = target->decode(bytes, 0);
    ASSERT_TRUE(succeeded(inst));
    auto result = inst->lift(b);
    ASSERT_TRUE(succeeded(result));
    ASSERT_TRUE(succeeded(verify(*result)));
    auto store = cast<Store>(*result);
    EXPECT_EQ(store.getDestination(), dest);
    if (dest.getType() != src.getType()) {
      auto input = store.getSource().getOwner<SExt>().getInput();
      EXPECT_EQ(input.getOwner<Load>().getSource(), src);
    } else {
      auto high = store.getSource().getOwner<AShr>();
      EXPECT_EQ(high.getLhs().getOwner<Load>().getSource(), src);
      auto type = cast<IntegerType>(dest.getType());
      EXPECT_EQ(high.getRhs().getOwner<Constant>().getValue(),
                b.getIntegerAttr(type, type.getWidth() - 1));
    }
  };
  check({0x66, 0x98}, target->ax, target->al);
  check({0x98}, target->eax, target->ax);
  check({0x48, 0x98}, target->rax, target->eax);
  check({0x66, 0x99}, target->dx, target->ax);
  check({0x99}, target->edx, target->eax);
  check({0x48, 0x99}, target->rdx, target->rax);
}

TEST(X86Test, ExtendOnMove) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto movzx = target->decode({0x0f, 0xb6, 0x00}, 0);
  auto movsxd = target->decode({0x48, 0x63, 0xc3}, 3);
  ASSERT_TRUE(succeeded(movzx) && succeeded(movsxd));
  auto narrow = movzx->lift(b);
  auto wide = movsxd->lift(b);
  ASSERT_TRUE(succeeded(narrow) && succeeded(wide));
  EXPECT_TRUE(succeeded(verify(*narrow)));
  EXPECT_TRUE(succeeded(verify(*wide)));
  auto extend = cast<Store>(*narrow).getSource().getOwner<ZExt>();
  EXPECT_EQ(extend.getInput().getOwner<Load>().getSource().getType(),
            RefType::get(b.getI8Type()));
  EXPECT_EQ(extend.getType(), b.getI32Type());
  auto sign = cast<Store>(*wide).getSource().getOwner<SExt>();
  EXPECT_EQ(sign.getInput().getOwner<Load>().getSource(), target->ebx);
  EXPECT_EQ(sign.getType(), b.getI64Type());
}

TEST(X86Test, ExtendedDestination) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto inst = target->decode({0x62, 0xfc, 0xf4, 0x10, 0x83, 0xc0, 0x7f}, 0);
  ASSERT_TRUE(succeeded(inst));
  auto add = inst->lift(b);
  ASSERT_TRUE(succeeded(add));
  EXPECT_TRUE(succeeded(verify(*add)));
  auto store = cast<Store>(*add);
  EXPECT_EQ(store.getDestination(), target->r17);
  EXPECT_EQ(
      store.getSource().getOwner<Add>().getLhs().getOwner<Load>().getSource(),
      target->r16);
}

TEST(X86Test, ControlAndDebugTransfers) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  for (auto mode : {x86::Mode::Long64, x86::Mode::Legacy32}) {
    auto *target = ctx.getOrLoadArchitecture<X86>(mode);
    auto check = [&](uint8_t opcode, Value destination, Value source) {
      auto inst = target->decode({0x0f, opcode, 0xd8}, 0);
      ASSERT_TRUE(succeeded(inst));
      auto root = inst->lift(b);
      ASSERT_TRUE(succeeded(root));
      ASSERT_TRUE(succeeded(verify(*root)));
      auto store = cast<Store>(*root);
      EXPECT_EQ(store.getDestination(), destination);
      EXPECT_EQ(store.getSource().getOwner<Load>().getSource(), source);
    };
    Value accumulator = target->is64Bit() ? target->rax : target->eax;
    check(0x20, accumulator, target->cr3);
    check(0x22, target->cr3, accumulator);
    check(0x21, accumulator, target->dr3);
    check(0x23, target->dr3, accumulator);
  }
}

TEST(X86Test, Exchange) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  auto reg = target->decode({0x93}, 0);
  ASSERT_TRUE(succeeded(reg));
  auto swap = reg->lift(b);
  ASSERT_TRUE(succeeded(swap));
  ASSERT_TRUE(succeeded(verify(*swap)));
  auto exchange = cast<Exchange>(*swap);
  EXPECT_EQ(exchange.getLhs(), target->ebx);
  EXPECT_EQ(exchange.getRhs(), target->eax);
  auto mem = target->decode({0x48, 0x87, 0x18}, 0);
  ASSERT_TRUE(succeeded(mem));
  swap = mem->lift(b);
  ASSERT_TRUE(succeeded(swap));
  ASSERT_TRUE(succeeded(verify(*swap)));
  exchange = cast<Exchange>(*swap);
  auto address = exchange.getLhs().getOwner<Deref>().getAddress();
  EXPECT_EQ(address.getOwner<Load>().getSource(), target->rax);
  EXPECT_EQ(exchange.getRhs(), target->rbx);
}

TEST(X86Test, NamedInputs) {
  BIRContext ctx;
  OpBuilder b(&ctx);
  auto *target = ctx.getOrLoadArchitecture<X86>(x86::Mode::Long64);
  EXPECT_FALSE(target->esp.getOwner());
  EXPECT_EQ(target->ah.getType(), b.getI8Type());
  EXPECT_EQ(target->r15w.getType(), b.getI16Type());
  EXPECT_EQ(target->r15d.getType(), b.getI32Type());
  EXPECT_EQ(target->r15.getType(), b.getI64Type());
  EXPECT_EQ(target->r16b.getType(), b.getI8Type());
  EXPECT_EQ(target->r31.getType(), b.getI64Type());
  EXPECT_EQ(target->mm7.getType(), b.getI64Type());
  EXPECT_EQ(target->k1.getType(), b.getI64Type());
  EXPECT_EQ(target->xmm0.getType(), b.getIntegerType(128));
  EXPECT_EQ(target->ymm16.getType(), b.getIntegerType(256));
  EXPECT_EQ(target->zmm31.getType(), b.getIntegerType(512));
}
} // namespace
