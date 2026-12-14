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

#define GET_ATTRDEF_CLASSES
#include "TestAttributes.h.inc"

#define GET_OP_CLASSES
#include "TestOps.h.inc"

namespace bir::test {
struct StateResource : SideEffects::Resource::Base<StateResource> {
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(StateResource)
  StringRef getName() const override { return "state"; }
  bool isAddressable() const override { return false; }
};
} // namespace bir::test

namespace bir::test::native {
class Target : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Target)
  explicit Target(BIRContext *ctx)
      : Architecture("native", ctx, TypeID::get<Target>()),
        memory(addValue("memory", IntegerType::get(ctx, 64))) {}

  Value memory;
};
} // namespace bir::test::native

namespace bir::test::bytecode {
class Target : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Target)
  explicit Target(BIRContext *ctx)
      : Architecture("bytecode", ctx, TypeID::get<Target>()),
        local(addValue("local", IntegerType::get(ctx, 32))) {}

  Value local;
};
} // namespace bir::test::bytecode

#endif // BIR_UNITTESTS_INTERFACES_TESTOPS_H
