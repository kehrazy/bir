//===- Python.cpp - Python architecture -----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"

#define GET_TYPEDEF_CLASSES
#include "bir/Architecture/Python/IL/PythonTypes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/Python/IL/PythonOps.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::Python)

Python::Python(BIRContext *context)
    : Architecture("python", context, TypeID::get<Python>()),
      localType(python::LocalType::get(context)) {}

Value Python::createLocal(StringRef name) { return addValue(name, localType); }

void Python::getEffects(
    python::LoadFast op,
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const {
  effects.emplace_back(MemoryEffects::Read::get(), &op.getLocalMutable());
}

void Python::getEffects(
    python::StoreFast op,
    llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const {
  effects.emplace_back(MemoryEffects::Write::get(), &op.getLocalMutable());
}

ControlFlow Python::getControlFlow(python::ReturnValue) const {
  return ControlFlow::getReturn();
}
