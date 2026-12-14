//===- RISCV.cpp - RISCV architecture -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/IR/BuiltinOps.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::RISCV)

RISCV::RISCV(BIRContext *context)
    : Architecture("riscv", context, TypeID::get<RISCV>()) {
  IntegerType type = IntegerType::get(context, 64);
  for (auto [index, reg] : llvm::enumerate(registers))
    reg = addValue(("x" + Twine(index + 1)).str(), type);
}

Value RISCV::getX(unsigned index) const {
  assert(index < 32 && "invalid integer register");
  if (index)
    return registers[index - 1];

  OpBuilder builder(getContext());
  return builder.constant(builder.getI64Type(), 0);
}

Value RISCV::lookupInput(StringRef name) {
  unsigned index;
  if (!name.consume_front("x") || name.getAsInteger(10, index) || index >= 32)
    return {};
  return getX(index);
}
