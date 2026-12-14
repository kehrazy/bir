//===- X86.h - X86 architecture ---------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86_H
#define BIR_ARCHITECTURE_X86_X86_H

#include "bir/Architecture/X86/IL/X86.h"
#include "bir/IR/Architecture.h"
#include "llvm/ADT/DenseMap.h"

namespace bir {
class X86 final : public Architecture {
public:
  explicit X86(BIRContext *context);

  /// Register views in 64-bit mode. A partial write preserves the remaining
  /// bits unless zeroExtendOnWrite is set.
  struct RegisterInfo {
    Value fullWidthRegister;
    unsigned bitOffset;
    bool zeroExtendOnWrite;
  };

  const RegisterInfo *getRegisterInfo(Value value) const;

#define X86_GPR(full, dword, word, lowByte) Value full, dword, word, lowByte;
#define X86_HIGH_BYTE(full, highByte) Value highByte;
#include "bir/Architecture/X86/X86Registers.def"

  FailureOr<Value> materializeCondition(x86::SubFlagsAttr flags,
                                        OpBuilder &builder,
                                        Instruction *producer,
                                        Attribute condition) const;
  FailureOr<Value> materializeCondition(x86::AddFlagsAttr flags,
                                        OpBuilder &builder,
                                        Instruction *producer,
                                        Attribute condition) const;

  void getEffects(
      x86::CPUID,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const;
  ControlFlow getControlFlow(x86::Ret) const;

private:
  llvm::DenseMap<Value, RegisterInfo> registerInfo;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::X86)

#endif // BIR_ARCHITECTURE_X86_X86_H
