//===- X86.h - X86 instruction decoding -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86_H
#define BIR_ARCHITECTURE_X86_X86_H

#include "bir/Architecture/X86/X86Architecture.h"

extern "C" {
#include "xed/xed-interface.h"
}

namespace bir {
struct X86::DecodedInstruction {
  const X86 *arch;
  ByteRangeLoc loc;
  StringAttr bytes;

  xed_iclass_enum_t getIClass() const {
    return xed_decoded_inst_get_iclass(&xed);
  }
  xed_iform_enum_t getIForm() const {
    return xed_decoded_inst_get_iform_enum(&xed);
  }
  StringRef getMnemonic() const;
  StringRef getIFormName() const;
  std::string getText() const;

  /// Return the direct destination if it can be resolved without a descriptor
  /// lookup. Real-mode far pointers are reported as linear addresses.
  IntegerAttr getBranchTarget() const;

  /// Return the address saved by a near call, at its operand width.
  IntegerAttr getReturnAddress() const;

  /// Return the implicit change to SP in bytes for a near call or return.
  std::optional<int32_t> getStackAdjustment() const;
  ControlFlow getControlFlow() const;
  x86::FlagsAttr getFlags() const;

  /// Build the expression at this instruction's byte location.
  FailureOr<Instruction *> lift(OpBuilder &builder) const;

private:
  friend class X86;
  DecodedInstruction(const X86 *arch, ByteRangeLoc loc, StringAttr bytes,
                     const xed_decoded_inst_t &xed)
      : arch(arch), loc(loc), bytes(bytes), xed(xed) {}

  xed_decoded_inst_t xed;
};
} // namespace bir

#endif // BIR_ARCHITECTURE_X86_X86_H
