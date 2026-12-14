//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_PARSER_PARSER_H
#define BIR_PARSER_PARSER_H

#include "bir/IR/OpImplementation.h"
#include "llvm/ADT/StringMap.h"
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

  template <typename... Ts>
  void addAttributes() {
    (attributes.try_emplace(Ts::name, &parse<Ts, Attribute>), ...);
  }
  template <typename... Ts>
  void addTypes() {
    (types.try_emplace(Ts::name, &parse<Ts, Type>), ...);
  }

  using AttributeParser = Attribute (*)(AsmParser &);
  using TypeParser = Type (*)(AsmParser &);
  AttributeParser getAttributeParser(StringRef name) const {
    return attributes.lookup(name);
  }
  TypeParser getTypeParser(StringRef name) const { return types.lookup(name); }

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
  template <typename T>
  using has_parse = decltype(T::parse(std::declval<AsmParser &>()));

  template <typename T, typename Base>
  static Base parse(AsmParser &parser) {
    if constexpr (llvm::is_detected<has_parse, T>::value)
      return T::parse(parser);
    else
      return T::get(parser.getContext());
  }

  llvm::StringMap<AttributeParser> attributes;
  llvm::StringMap<TypeParser> types;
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
