//===- Architecture.h - Architecture state ----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_ARCHITECTURE_H
#define BIR_IR_ARCHITECTURE_H

#include "bir/IR/BIRContext.h"
#include "bir/IR/Value.h"
#include <string>

namespace bir {
/// An architecture's context-local state.
class Architecture {
public:
  /// Bind the models declared on the architecture record once per context.
  /// A client-supplied external model takes precedence across configurations.
  template <typename... Interfaces>
  struct InterfaceList {
    template <typename Concrete>
    static void registerModels(BIRContext &context, Object object) {
      (
          [&] {
            if (!object.getInterface<Interfaces>())
              context.attachInterface<
                  typename Interfaces::template Model<Concrete>>();
          }(),
          ...);
    }
  };
  using Interfaces = InterfaceList<>;
  Object getAsObject() const { return object; }

  virtual ~Architecture();
  Architecture(const Architecture &) = delete;
  Architecture &operator=(const Architecture &) = delete;

  /// Targets with constructor arguments profile their configuration here.
  static void profile(llvm::FoldingSetNodeID &) {}

  BIRContext *getContext() const { return context; }
  StringRef getName() const { return name; }
  /// Resolve an implicit input in this architecture's assembly scope.
  virtual Value lookupInput(StringRef name) { return {}; }
  /// Resolve an alternate typed view when explicitly requested by assembly.
  virtual Value getInputView(Value input, Type type) const { return {}; }

  TypeID getTypeID() const { return typeID; }

protected:
  Architecture(StringRef name, BIRContext *context, TypeID typeID);
  Value addValue(StringRef name, Type type);

private:
  friend class BIRContext;
  Object object;
  BIRContext *context;
  std::string name;
  TypeID typeID;
};
} // namespace bir

#endif // BIR_IR_ARCHITECTURE_H
