//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_PARSER_PARSER_H
#define BIR_PARSER_PARSER_H

#include "bir/AsmParser/AsmParser.h"

namespace bir {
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

/// Print assembly that can be parsed with this configuration. Include input
/// types whenever the architecture cannot supply them all.
void printAssembly(Block &block, raw_ostream &os, bool generic,
                   const ParserConfig &config,
                   FallbackAsmResourceMap &resources);

/// Reparse in a fresh context and compare generic assembly, including types,
/// locations and resources. Only write the requested spelling on success.
LogicalResult verifyAssemblyRoundtrip(Block &block, raw_ostream &os,
                                      bool generic, const ParserConfig &config,
                                      FallbackAsmResourceMap &resources);

/// Parse one complete type or return a null type after emitting a diagnostic.
Type parseType(StringRef text, const ParserConfig &config);

/// Parse one complete attribute or return a null attribute on failure.
Attribute parseAttribute(StringRef text, const ParserConfig &config);
} // namespace bir

#endif // BIR_PARSER_PARSER_H
