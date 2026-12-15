//===- X86.h - X86 instructions ---------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_IL_X86_H
#define BIR_ARCHITECTURE_X86_IL_X86_H

#include "bir/Interfaces/SideEffectInterfaces.h"

namespace bir::x86 {
/// The processor's internal wrapping key has no addressable storage.
struct WrappingKeyResource : SideEffects::Resource::Base<WrappingKeyResource> {
  StringRef getName() const final { return "X86::WrappingKey"; }
};
/// The expanded round keys retained between PadLock operations.
struct PadLockKeyResource : SideEffects::Resource::Base<PadLockKeyResource> {
  StringRef getName() const final { return "X86::PadLockKey"; }
};
/// Processor-managed memory and storage encryption key tables.
struct PlatformKeysResource
    : SideEffects::Resource::Base<PlatformKeysResource> {
  StringRef getName() const final { return "X86::PlatformKeys"; }
};
} // namespace bir::x86

#define GET_ATTRDEF_CLASSES
#include "bir/Architecture/X86/IL/X86Attributes.h.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/X86/IL/X86Ops.h.inc"

namespace bir {
class DialectRegistry;
void registerX86Dialect(DialectRegistry &registry);
} // namespace bir

#endif // BIR_ARCHITECTURE_X86_IL_X86_H
