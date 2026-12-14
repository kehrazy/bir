//===- Python.h - Python architecture ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_PYTHON_PYTHON_H
#define BIR_ARCHITECTURE_PYTHON_PYTHON_H

#include "bir/Architecture/Python/IL/Python.h"
#include "bir/IR/Architecture.h"

namespace bir {
class Python final : public Architecture {
public:
  explicit Python(BIRContext *context);

  /// Allocate a distinct binding even when two frames use the same local name.
  Value createLocal(StringRef name);

  void getEffects(
      python::LoadFast op,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const;
  void getEffects(
      python::StoreFast op,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const;
  ControlFlow getControlFlow(python::ReturnValue) const;

private:
  python::LocalType localType;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::Python)

#endif // BIR_ARCHITECTURE_PYTHON_PYTHON_H
