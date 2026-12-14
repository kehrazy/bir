//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_PARSER_PARSER_H
#define BIR_PARSER_PARSER_H

#include "bir/IR/InstructionSupport.h"
#include <functional>

namespace bir {
class ParserConfig {
public:
  explicit ParserConfig(BIRContext *context);

  template <typename... Ops>
  void addOperations() {
    (addOperation(InstructionName::get<Ops>(context)), ...);
  }

  ArrayRef<InstructionName> getInfixOperators() const { return infixOperators; }

  using InputResolver = std::function<Value(StringRef)>;
  void setInputResolver(InputResolver resolver) {
    resolveInput = std::move(resolver);
  }
  bool hasInputResolver() const { return bool(resolveInput); }
  Value lookupInput(StringRef name) const {
    return resolveInput ? resolveInput(name) : Value();
  }

  void allowUnregisteredDialects(bool allow = true) {
    allowUnregistered = allow;
  }
  bool allowsUnregisteredDialects() const { return allowUnregistered; }
  BIRContext *getContext() const { return context; }

private:
  void addOperation(InstructionName name);
  SmallVector<InstructionName> infixOperators;
  InputResolver resolveInput;
  BIRContext *context;
  bool allowUnregistered = false;
};

/// Append the expressions in a buffer to a block in evaluation order. The
/// destination is unchanged on failure. Only named inputs are shared.
LogicalResult parseSourceString(StringRef source, Block *block,
                                const ParserConfig &config,
                                StringRef sourceName = "<string>");

/// Parse one complete type or return a null type after emitting a diagnostic.
Type parseType(StringRef text, const ParserConfig &config);

/// Parse one complete attribute or return a null attribute on failure.
Attribute parseAttribute(StringRef text, const ParserConfig &config);
} // namespace bir

#endif // BIR_PARSER_PARSER_H
