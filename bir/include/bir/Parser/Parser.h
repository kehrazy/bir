//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_PARSER_PARSER_H
#define BIR_PARSER_PARSER_H

#include "bir/IR/Attributes.h"
#include "bir/IR/Types.h"

namespace bir {
class ParserConfig {
public:
  explicit ParserConfig(BIRContext *context) : context(context) {}
  BIRContext *getContext() const { return context; }

private:
  BIRContext *context;
};

/// Parse one complete type or return a null type after emitting a diagnostic.
Type parseType(StringRef text, const ParserConfig &config);

/// Parse one complete attribute or return a null attribute on failure.
Attribute parseAttribute(StringRef text, const ParserConfig &config);
} // namespace bir

#endif // BIR_PARSER_PARSER_H
