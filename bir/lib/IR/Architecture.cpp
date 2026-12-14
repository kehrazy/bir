//===- Architecture.cpp - Target architecture -----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Architecture.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/ErrorHandling.h"

using namespace bir;

namespace bir::detail {
struct RegisterImpl final : ValueImpl {
  RegisterImpl(Type type, Architecture *owner, unsigned index, StringRef name)
      : ValueImpl(type, Kind::Register), owner(owner), index(index),
        name(name) {}

  ~RegisterImpl() { dropAllUses(); }

  Architecture *owner;
  unsigned index;
  StringRef name;
};
} // namespace bir::detail

Architecture::Architecture(StringRef name, BIRContext *context, TypeID typeID)
    : context(context), name(name.str()), typeID(typeID) {}

Architecture::~Architecture() = default;

Register Architecture::addRegister(StringRef name, Type type) {
  assert(!name.empty() && "expected a register name");
  assert(type && type.getContext() == context && "invalid register type");
  auto [it, inserted] = registersByName.try_emplace(name);
  if (!inserted)
    llvm::report_fatal_error("duplicate register '" + name + "' in " +
                             getName());
  Register reg(context->create<detail::RegisterImpl>(
      type, this, registers.size(), it->getKey()));
  it->second = reg;
  registers.push_back(reg);
  return reg;
}

Architecture *Register::getOwner() const {
  return static_cast<detail::RegisterImpl *>(impl)->owner;
}

unsigned Register::getRegisterNumber() const {
  return static_cast<detail::RegisterImpl *>(impl)->index;
}

StringRef Register::getName() const {
  return static_cast<detail::RegisterImpl *>(impl)->name;
}
