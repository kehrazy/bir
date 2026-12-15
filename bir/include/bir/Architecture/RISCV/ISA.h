//===- ISA.h - RISC-V ISA configuration -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_ISA_H
#define BIR_ARCHITECTURE_RISCV_ISA_H

#include "bir/Architecture/RISCV/RISCVEnums.h.inc"
#include "bir/IR/Location.h"

namespace bir::riscv {
struct Version {
  unsigned major;
  unsigned minor;
};

/// Each supported extension has a single revision. An explicit revision
/// in an ISA string must match the one implemented by the architecture.
Version getVersion(Extension extension);

/// A normalized ISA, including implied extensions. The default is RV64I.
class ISA {
public:
  static FailureOr<ISA> parse(Location loc, StringRef name,
                              bool enableExperimentalExtensions = false);

  unsigned getXLen() const { return xlen; }
  /// Physical register widths in bits. Zero denotes an absent register file.
  unsigned getFLen() const { return flen; }
  unsigned getMinVLen() const;
  unsigned getNumRegisters() const {
    return hasExtension(Extension::E) ? 16 : 32;
  }
  bool hasExtension(Extension extension) const {
    return llvm::is_contained(extensions, extension);
  }
  ArrayRef<Extension> getExtensions() const { return extensions; }

private:
  unsigned xlen = 64;
  unsigned flen = 0;
  SmallVector<Extension, 8> extensions = {Extension::I};
};
} // namespace bir::riscv

#endif // BIR_ARCHITECTURE_RISCV_ISA_H
