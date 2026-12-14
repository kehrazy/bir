//===- RISCV.h - RISCV architecture -----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_RISCV_H
#define BIR_ARCHITECTURE_RISCV_RISCV_H

#include "bir/Architecture/RISCV/IL/RISCV.h"
#include "bir/IR/Architecture.h"

namespace bir {
class RISCV final : public Architecture {
public:
  explicit RISCV(BIRContext *context);

  /// Return the hardwired zero for x0 and the implicit input for x1 through
  /// x31.
  Value getX(unsigned index) const;

  ControlFlow getControlFlow(riscv::J jump) const;
  ControlFlow getControlFlow(riscv::Ret) const;

private:
  Value registers[31];
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::RISCV)

#endif // BIR_ARCHITECTURE_RISCV_RISCV_H
