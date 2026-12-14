//===- BIRContext.h - Context for binary analysis ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BIRCONTEXT_H
#define BIR_IR_BIRCONTEXT_H

#include "bir/IR/Object.h"
#include "llvm/ADT/DenseMap.h"
#include <memory>

namespace bir {
/// Owns the classes used to interpret objects in one analysis.
class BIRContext {
public:
  BIRContext();
  ~BIRContext();

  /// Bind a caller-owned value without copying it or extending its lifetime.
  template <typename T>
  Object bind(T &value) {
    return Object(getOrCreateClass(TypeID::get<std::remove_const_t<T>>()),
                  std::addressof(value));
  }

private:
  Object::Class *getOrCreateClass(TypeID typeID);

  llvm::DenseMap<TypeID, std::unique_ptr<Object::Class>> classes;
};
} // namespace bir

#endif // BIR_IR_BIRCONTEXT_H
