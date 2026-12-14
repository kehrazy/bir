//===- AsmState.h - BIR assembly state --------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_ASMSTATE_H
#define BIR_IR_ASMSTATE_H

#include "bir/IR/DialectRegistry.h"

namespace bir {
class ParserConfig {
public:
  explicit ParserConfig(BIRContext *context);

  ParserConfig(BIRContext *context, const DialectRegistry &registry);
  std::optional<InstructionName> getInfixOperator(StringRef spelling) const {
    auto it = infixOperators.find(spelling);
    if (it == infixOperators.end())
      return std::nullopt;
    return it->second;
  }
  const DialectRegistry *getRegistry() const { return registry; }
  bool hasInputResolver() const { return !architectures.empty(); }
  Value lookupInput(StringRef name) const;

  void allowUnregisteredDialects(bool allow = true) {
    allowUnregistered = allow;
  }
  bool allowsUnregisteredDialects() const { return allowUnregistered; }
  BIRContext *getContext() const { return context; }

private:
  const DialectRegistry *registry = nullptr;
  SmallVector<Architecture *, 1> architectures;
  void addOperation(InstructionName name);
  llvm::StringMap<InstructionName> infixOperators;
  BIRContext *context;
  bool allowUnregistered = false;
};
} // namespace bir

#endif // BIR_IR_ASMSTATE_H
