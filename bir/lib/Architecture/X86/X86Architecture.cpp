//===- X86Architecture.cpp - X86 architecture state -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86Architecture.h"
#include "llvm/ADT/StringSwitch.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::X86)

X86::X86(BIRContext *context, x86::Mode mode, x86::Features features)
    : Architecture("x86", context, TypeID::get<X86>()), mode(mode),
      features(features),
      linearAddressType(IntegerType::get(context, is64Bit() ? 64 : 32)) {
#define X86_VALUE(name, reg, width)                                            \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"

  switch (mode) {
  case x86::Mode::Real16:
  case x86::Mode::Legacy16:
  case x86::Mode::Compat16:
    stackPointer = sp;
    framePointer = bp;
    break;
  case x86::Mode::Real32:
  case x86::Mode::Legacy32:
  case x86::Mode::Compat32:
    stackPointer = esp;
    framePointer = ebp;
    break;
  case x86::Mode::Long64:
    stackPointer = rsp;
    framePointer = rbp;
    break;
  }

  if (!is64Bit()) {
    csbase = addValue("csbase", linearAddressType);
    dsbase = addValue("dsbase", linearAddressType);
    esbase = addValue("esbase", linearAddressType);
    ssbase = addValue("ssbase", linearAddressType);
  }
  fsbase = addValue("fsbase", linearAddressType);
  gsbase = addValue("gsbase", linearAddressType);
}

Value X86::lookupInput(StringRef name) const {
  return llvm::StringSwitch<Value>(name)
#define X86_VALUE(name, reg, width) .Case(#name, name)
#include "bir/Architecture/X86/X86Values.def"
      .Case("csbase", csbase)
      .Case("dsbase", dsbase)
      .Case("esbase", esbase)
      .Case("ssbase", ssbase)
      .Case("fsbase", fsbase)
      .Case("gsbase", gsbase)
      .Default({});
}
