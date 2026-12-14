//===- ParserState.h - BIR assembly parser state ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ASMPARSER_PARSERSTATE_H
#define BIR_LIB_ASMPARSER_PARSERSTATE_H

#include "Lexer.h"
#include "bir/AsmParser/AsmParserState.h"
#include "bir/AsmParser/CodeComplete.h"
#include "bir/Parser/Parser.h"

namespace bir::detail {
//===----------------------------------------------------------------------===//
// SymbolState
//===----------------------------------------------------------------------===//

/// This class contains record of any parsed top-level symbols.
struct SymbolState {
  /// A map from attribute alias identifier to Attribute.
  llvm::StringMap<Attribute> attributeAliasDefinitions;

  /// A map from type alias identifier to Type.
  llvm::StringMap<Type> typeAliasDefinitions;

  llvm::DenseMap<
      const OpAsmDialectInterface *,
      llvm::StringMap<std::pair<std::string, AsmDialectResourceHandle>>>
      dialectResources;
};

/// This class refers to all of the state maintained globally by the parser,
/// such as the current lexer position etc.
struct ParserState {
  ParserState(const llvm::SourceMgr &sourceMgr, const ParserConfig &config,
              SymbolState &symbols, AsmParserState *asmState = nullptr,
              AsmParserCodeCompleteContext *codeCompleteContext = nullptr)
      : config(config),
        lex(sourceMgr, config.getContext(), codeCompleteContext),
        curToken(lex.lexToken()), lastToken(Token::error, ""), symbols(symbols),
        asmState(asmState), codeCompleteContext(codeCompleteContext) {}

  ParserState(const ParserState &) = delete;
  void operator=(const ParserState &) = delete;

  /// The configuration used to setup the parser.
  const ParserConfig &config;

  /// The lexer for the source file we're parsing.
  Lexer lex;

  /// This is the next token that hasn't been consumed yet.
  Token curToken;

  /// This is the last token that has been consumed.
  Token lastToken;

  /// The current state for symbol parsing.
  SymbolState &symbols;

  /// Optional source ranges for the definitions and uses in the input.
  AsmParserState *asmState;
  AsmParserCodeCompleteContext *codeCompleteContext;

  SmallVector<StringRef> defaultDialectStack{""};
};
} // namespace bir::detail

#endif // BIR_LIB_ASMPARSER_PARSERSTATE_H
