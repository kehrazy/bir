//===- Architecture.h - Target architecture ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_ARCHITECTURE_H
#define BIR_IR_ARCHITECTURE_H

#include "bir/IR/Value.h"
#include "llvm/ADT/StringMap.h"

namespace bir {
/// A target's context-local state. Targets without registers leave the
/// register list empty.
class Architecture {
public:
  virtual ~Architecture();
  Architecture(const Architecture &) = delete;
  Architecture &operator=(const Architecture &) = delete;

  BIRContext *getContext() const { return context; }
  StringRef getName() const { return name; }
  TypeID getTypeID() const { return typeID; }

  ArrayRef<Register> getRegisters() const { return registers; }
  Register getRegister(unsigned index) const { return registers[index]; }
  Register getRegisterByName(StringRef name) const {
    return registersByName.lookup(name);
  }

protected:
  Architecture(StringRef name, BIRContext *context, TypeID typeID);
  Register addRegister(StringRef name, Type type);

private:
  BIRContext *context;
  std::string name;
  TypeID typeID;
  llvm::StringMap<Register> registersByName;
  SmallVector<Register, 0> registers;
};
} // namespace bir

#endif // BIR_IR_ARCHITECTURE_H
