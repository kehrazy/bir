//===- RISCV.h - RISCV architecture -----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_RISCV_H
#define BIR_ARCHITECTURE_RISCV_RISCV_H

#include "bir/Architecture/RISCV/ISA.h"
#include "bir/IR/Architecture.h"
#include "bir/IR/Location.h"

namespace bir {
namespace riscv {
#define GEN_ARCH_RISCV_FEATURES
#include "bir/Architecture/Architectures.h.inc"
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
