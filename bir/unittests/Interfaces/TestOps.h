//===- TestOps.h - Interface test operations --------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_UNITTESTS_INTERFACES_TESTOPS_H
#define BIR_UNITTESTS_INTERFACES_TESTOPS_H

#include "bir/IR/Architecture.h"
#include "bir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "TestOps.h.inc"

namespace bir::test::native {
class Target : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Target)
  explicit Target(BIRContext *ctx)
      : Architecture("native", ctx, TypeID::get<Target>()),
        memory(addValue("memory", IntegerType::get(ctx, 64))),
        flags{StringAttr::get(ctx, "negative"),
              StringAttr::get(ctx, "overflow"), StringAttr::get(ctx, "zero")},
        signedLess(StringAttr::get(ctx, "signed_less")) {}

  void
  getEffects(CPUID,
             llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &) const {}
  void getEffects(
      Write,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const {
    effects.emplace_back(MemoryEffects::Write::get(), memory, resource);
  }

  FailureOr<Value> materializeCondition(OpBuilder &builder,
                                        Instruction *producer,
                                        Attribute condition) const;

  Value memory;
  SmallVector<Attribute, 3> flags;
  StringAttr signedLess;
  SideEffects::Resource *resource = SideEffects::DefaultResource::get();
};
} // namespace bir::test::native

namespace bir::test::bytecode {
class Target : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Target)
  explicit Target(BIRContext *ctx)
      : Architecture("bytecode", ctx, TypeID::get<Target>()),
        local(addValue("local", IntegerType::get(ctx, 32))) {}

  void getEffects(
      ReadLocal,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const {
    effects.emplace_back(MemoryEffects::Read::get(), local);
  }

  Value local;
};
} // namespace bir::test::bytecode

#endif // BIR_UNITTESTS_INTERFACES_TESTOPS_H
