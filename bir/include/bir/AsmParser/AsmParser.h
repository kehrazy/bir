//===- AsmParser.h - BIR AsmParser Library Interface ------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ASMPARSER_ASMPARSER_H
#define BIR_ASMPARSER_ASMPARSER_H

#include "bir/IR/AsmState.h"
#include <cstddef>

namespace llvm {
class SourceMgr;
class StringRef;
} // namespace llvm

namespace bir {
class AsmParserState;
class AsmParserCodeCompleteContext;

/// Append the operations in the main source buffer to the given block.
/// Record the locations of operations, blocks and aliases in `asmState` when
/// requested. A completion context may intercept parsing at its cursor.
LogicalResult
parseAsmSourceFile(const llvm::SourceMgr &sourceMgr, Block *block,
                   const ParserConfig &config,
                   AsmParserState *asmState = nullptr,
                   AsmParserCodeCompleteContext *codeCompleteContext = nullptr);

/// This parses a single BIR attribute to a BIR context if it was valid. If
/// not, an error diagnostic is emitted to the context and a null value is
/// returned.
/// If `numRead` is provided, it is set to the number of consumed characters on
/// successful parse. Otherwise, parsing fails if the entire string is not
/// consumed.
/// Some internal copying can be skipped if the source string is known to be
/// null terminated.
Attribute parseAttribute(llvm::StringRef attrStr, BIRContext *context,
                         Type type = {}, size_t *numRead = nullptr,
                         bool isKnownNullTerminated = false);

/// This parses a single BIR type to a BIR context if it was valid. If not,
/// an error diagnostic is emitted to the context.
/// If `numRead` is provided, it is set to the number of consumed characters on
/// successful parse. Otherwise, parsing fails if the entire string is not
/// consumed.
/// Some internal copying can be skipped if the source string is known to be
/// null terminated.
Type parseType(llvm::StringRef typeStr, BIRContext *context,
               size_t *numRead = nullptr, bool isKnownNullTerminated = false);
} // namespace bir

#endif // BIR_ASMPARSER_ASMPARSER_H
