//===- Architecture.cpp - Target architecture -----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Architecture.h"
#include "bir/IR/BuiltinAttributes.h"

using namespace bir;

namespace bir::detail {
struct ArgumentImpl final : ValueImpl {
  ArgumentImpl(Type type, StringAttr name)
      : ValueImpl(type, Kind::Argument), name(name) {}

  ~ArgumentImpl() { dropAllUses(); }

  StringAttr name;
};
} // namespace bir::detail

Architecture::Architecture(StringRef name, BIRContext *context, TypeID typeID)
    : context(context), name(name.str()), typeID(typeID) {}

Architecture::~Architecture() = default;

Value Architecture::addValue(StringRef name, Type type) {
  assert(type && type.getContext() == context && "invalid input type");
  return context->create<detail::ArgumentImpl>(type,
                                               StringAttr::get(context, name));
}

StringRef Value::getName() const {
  if (impl->getKind() == detail::ValueImpl::Kind::Argument)
    return static_cast<detail::ArgumentImpl *>(impl)->name.getValue();
  return {};
}
