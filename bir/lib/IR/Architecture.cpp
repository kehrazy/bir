//===- Architecture.cpp - Architecture state ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Architecture.h"

using namespace bir;

Architecture::Architecture(StringRef name, BIRContext *context, TypeID typeID)
    : context(context), name(name.str()), typeID(typeID) {}

Architecture::~Architecture() = default;

Value Architecture::addValue(StringRef name, Type type) {
  assert(type && type.getContext() == context && "invalid input type");
  return Value::createInput(name, type);
}
