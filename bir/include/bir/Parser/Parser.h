//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_PARSER_PARSER_H
#define BIR_PARSER_PARSER_H

#include "bir/IR/DialectRegistry.h"

#include "llvm/ADT/StringMap.h"

namespace llvm {
class SourceMgr;
} // namespace llvm

namespace bir {
class AsmParserState;
class AsmParserCodeCompleteContext;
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

/// Parse the main file in the source manager into the given block.
LogicalResult
parseSourceFile(const llvm::SourceMgr &sourceMgr, Block *block,
                const ParserConfig &config, AsmParserState *asmState = nullptr,
                AsmParserCodeCompleteContext *codeCompleteContext = nullptr);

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
