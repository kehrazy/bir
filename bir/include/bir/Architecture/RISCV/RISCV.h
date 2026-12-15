//===- RISCV.h - RISCV architecture -----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_RISCV_H
#define BIR_ARCHITECTURE_RISCV_RISCV_H

#include "bir/IR/Architecture.h"
#include "bir/IR/Location.h"
#include "llvm/Support/RISCVISAUtils.h"

namespace bir {
namespace riscv {
#define GEN_ARCH_RISCV_FEATURES
#include "bir/Architecture/Architectures.h.inc"

/// A normalized ISA, including versions and implied extensions. The default
/// is RV64I. Parse the ISA once, before looking up the architecture.
class ISA {
public:
  static FailureOr<ISA> parse(Location loc, StringRef march,
                              bool enableExperimentalExtensions = false);

  unsigned getXLen() const { return xlen; }
  unsigned getNumRegisters() const { return hasExtension("e") ? 16 : 32; }
  bool hasExtension(StringRef name) const {
    return extensions.find(name) != extensions.end();
  }
  const llvm::RISCVISAUtils::OrderedExtensionMap &getExtensions() const {
    return extensions;
  }

private:
  unsigned xlen = 64;
  llvm::RISCVISAUtils::OrderedExtensionMap extensions = {{"i", {2, 1}}};
};
} // namespace riscv

class RISCV final : public Architecture {
public:
  explicit RISCV(BIRContext *context, riscv::ISA isa = {},
                 riscv::Features features = {});
  static void profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa = {},
                      riscv::Features features = {});
  const riscv::ISA &getISA() const { return isa; }

  /// Return zero for x0. RV32E and RV64E only expose x1 through x15.
  Value getX(unsigned index) const;
  Value lookupInput(StringRef name) override;

private:
  riscv::ISA isa;
  SmallVector<Value, 31> registers;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::RISCV)

#endif // BIR_ARCHITECTURE_RISCV_RISCV_H
