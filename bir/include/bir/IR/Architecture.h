//===- Architecture.h - Architecture state ----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_ARCHITECTURE_H
#define BIR_IR_ARCHITECTURE_H

#include "bir/IR/Value.h"
#include <string>

namespace bir {
/// An architecture's context-local state.
class Architecture {
public:
  virtual ~Architecture();
  Architecture(const Architecture &) = delete;
  Architecture &operator=(const Architecture &) = delete;

  /// Targets with constructor arguments profile their configuration here.
  static void profile(llvm::FoldingSetNodeID &) {}

  BIRContext *getContext() const { return context; }
  StringRef getName() const { return name; }
  /// Resolve an implicit input in this architecture's assembly scope.
  virtual Value lookupInput(StringRef name) { return {}; }

  TypeID getTypeID() const { return typeID; }

protected:
  Architecture(StringRef name, BIRContext *context, TypeID typeID);
  Value addValue(StringRef name, Type type);

private:
  BIRContext *context;
  std::string name;
  TypeID typeID;
};
} // namespace bir

#endif // BIR_IR_ARCHITECTURE_H
