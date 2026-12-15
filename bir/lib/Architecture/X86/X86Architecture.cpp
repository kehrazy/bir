//===- X86Architecture.cpp - X86 architecture state -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86Architecture.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/ADT/Twine.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::X86)

X86::X86(BIRContext *context, x86::Mode mode, x86::Features features,
         x86::ABI abi)
    : Architecture("x86", context, TypeID::get<X86>()), mode(mode),
      features(features), abi(abi),
      linearAddressType(IntegerType::get(context, is64Bit() ? 64 : 32)) {
#define X86_VALUE(name, reg, width)                                            \
  name = addValue(#name, IntegerType::get(context, width));
#include "bir/Architecture/X86/X86Values.def"

  xinuse = addValue("xinuse", IntegerType::get(context, 64));
  pkru = addValue("pkru", IntegerType::get(context, 32));
  seam = addValue("seam", IntegerType::get(context, 1));
  seam_loader = addValue("seam_loader", IntegerType::get(context, 1));
  mov_ss_shadow = addValue("mov_ss_shadow", IntegerType::get(context, 1));
  enclave = addValue("enclave", IntegerType::get(context, 1));
  smm = addValue("smm", IntegerType::get(context, 1));
  vmx = addValue("vmx", IntegerType::get(context, 1));
  vmx_nonroot = addValue("vmx_nonroot", IntegerType::get(context, 1));
  padlock_cw = addValue("padlock_cw", IntegerType::get(context, 128));
  vmcs = addValue("vmcs", IntegerType::get(context, 64));
  auto segment = IntegerType::get(context, 128);
  fsState = addValue("fs_state", segment);
  gsState = addValue("gs_state", segment);
  ldtrState = addValue("ldtr_state", segment);
  trState = addValue("tr_state", segment);
  transactional = addValue("transactional", IntegerType::get(context, 1));
  ldtDescriptor = addValue("ldt_descriptor", IntegerType::get(context, 128));
  taskDescriptor = addValue("task_descriptor", IntegerType::get(context, 128));
  gif = addValue("gif", IntegerType::get(context, 1));
  mxcsrMask = addValue("mxcsr_mask", IntegerType::get(context, 32));
  ftop = addValue("ftop", IntegerType::get(context, 3));
  fc0 = addValue("fc0", IntegerType::get(context, 1));
  fc1 = addValue("fc1", IntegerType::get(context, 1));
  fc2 = addValue("fc2", IntegerType::get(context, 1));
  fc3 = addValue("fc3", IntegerType::get(context, 1));
  auto tile = VectorType::get({16, 64}, IntegerType::get(context, 8));
  for (unsigned i = 0; i < std::size(tmm); ++i)
    tmm[i] = addValue(("tmm" + llvm::Twine(i)).str(), tile);
  for (unsigned i = 0; i < std::size(st); ++i) {
    st[i] =
        addValue(("st" + llvm::Twine(i)).str(), FloatType::get(context, 80));
    ftag[i] =
        addValue(("ftag" + llvm::Twine(i)).str(), IntegerType::get(context, 2));
  }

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
}

std::optional<unsigned> X86::getIntegerArgumentSlot(Value input) const {
  if (!is64Bit() || abi == x86::ABI::Unknown)
    return std::nullopt;

  // Match the integer locations in X86CallingConv.td. A partial read
  // identifies a slot without establishing the declared parameter width.
  if (abi == x86::ABI::SysV) {
    if (input == rdi || input == edi || input == di || input == dil)
      return 0;
    if (input == rsi || input == esi || input == si || input == sil)
      return 1;
  }
  if (input == rdx || input == edx || input == dx || input == dl)
    return abi == x86::ABI::SysV ? 2 : 1;
  if (input == rcx || input == ecx || input == cx || input == cl)
    return abi == x86::ABI::SysV ? 3 : 0;
  if (input == r8 || input == r8d || input == r8w || input == r8b)
    return abi == x86::ABI::SysV ? 4 : 2;
  if (input == r9 || input == r9d || input == r9w || input == r9b)
    return abi == x86::ABI::SysV ? 5 : 3;
  return std::nullopt;
}

void X86::getStorageAliases(
    llvm::function_ref<void(ArrayRef<StorageAlias>)> visit) const {
#define X86_VALUE(name, reg, width)
#define X86_ALIAS_GROUP(...) visit({__VA_ARGS__});
#define X86_GPR_GROUP(q, d, w, b, offset)                                      \
  visit({{q, 0}, {d, 0, is64Bit()}, {w, 0}, {b, offset}});
#include "bir/Architecture/X86/X86Values.def"

  visit({fs, fsState});
  visit({fsbase, fsState});
  visit({gs, gsState});
  visit({gsbase, gsState});
  visit({ldtr, ldtrState});
  visit({tr, trState});
  for (Value field : {ftop, fc0, fc1, fc2, fc3})
    visit({fsw, field});
  for (Value tag : ftag)
    visit({ftw, tag});
  // TOP selects the physical x87 register behind each logical slot.
  for (Value slot : st)
    for (Value mm : {mm0, mm1, mm2, mm3, mm4, mm5, mm6, mm7})
      visit({slot, mm});
}

Value X86::lookupInput(StringRef name) {
  if (!name.empty() && name.back() >= '0' && name.back() <= '7') {
    unsigned index = name.back() - '0';
    if (name.drop_back() == "st")
      return st[index];
    if (name.drop_back() == "ftag")
      return ftag[index];
    if (name.drop_back() == "tmm")
      return tmm[index];
  }
  return llvm::StringSwitch<Value>(name)
#define X86_VALUE(name, reg, width) .Case(#name, name)
#include "bir/Architecture/X86/X86Values.def"
      .Case("xinuse", xinuse)
      .Case("pkru", pkru)
      .Case("seam", seam)
      .Case("seam_loader", seam_loader)
      .Case("mov_ss_shadow", mov_ss_shadow)
      .Case("enclave", enclave)
      .Case("smm", smm)
      .Case("vmx", vmx)
      .Case("vmx_nonroot", vmx_nonroot)
      .Case("padlock_cw", padlock_cw)
      .Case("vmcs", vmcs)
      .Case("fs_state", fsState)
      .Case("gs_state", gsState)
      .Case("ldtr_state", ldtrState)
      .Case("tr_state", trState)
      .Case("transactional", transactional)
      .Case("ldt_descriptor", ldtDescriptor)
      .Case("task_descriptor", taskDescriptor)
      .Case("gif", gif)
      .Case("mxcsr_mask", mxcsrMask)
      .Case("ftop", ftop)
      .Case("fc0", fc0)
      .Case("fc1", fc1)
      .Case("fc2", fc2)
      .Case("fc3", fc3)
      .Case("csbase", csbase)
      .Case("dsbase", dsbase)
      .Case("esbase", esbase)
      .Case("ssbase", ssbase)
      .Default({});
}
