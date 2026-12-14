//===- Parser.h - BIR assembly parser ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ASMPARSER_PARSER_H
#define BIR_LIB_ASMPARSER_PARSER_H

#include "ParserState.h"
#include "bir/IR/Builders.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Diagnostics.h"
#include "bir/IR/OpImplementation.h"

namespace bir::detail {
class Parser {
public:
  explicit Parser(ParserState &state)
      : state(state), config(state.config), context(config.getContext()),
        builder(context) {}

  using Operand = OpAsmParser::UnresolvedOperand;
  ParseResult resolveOperand(const Operand &operand, Type type,
                             llvm::SmallVectorImpl<Value> &result);
  ParseResult parseBlock(Block &block);
  ParseResult parseType(Type &type);
  ParseResult parseTypeListParens(llvm::SmallVectorImpl<Type> &types);
  ParseResult parseFunctionResultTypes(llvm::SmallVectorImpl<Type> &elements);
  ParseResult parseAttribute(Attribute &attr, Type type = {});
  ParseResult parseDictionary(DictionaryAttr &dict);
  ParseResult parseRegion(Region &region);
  ParseResult parseSuccessor(Block *&dest);
  ParseResult parseSuccessors(llvm::SmallVectorImpl<Block *> &destinations);
  ParseResult parseExpression(Block &block, Value &value, Type expected = {},
                              unsigned minPrecedence = 0,
                              Operand *unresolved = nullptr);
  ParseResult parseEnd() {
    if (getToken().isNot(Token::eof))
      return emitError("unexpected trailing input");
    return success();
  }

  //===--------------------------------------------------------------------===//
  // Error Handling
  //===--------------------------------------------------------------------===//

  /// Emit an error and return failure.
  InFlightDiagnostic emitError(const Twine &message = {});
  InFlightDiagnostic emitError(SMLoc loc, const Twine &message = {});

  /// Emit an error about a "wrong token".  If the current token is at the
  /// start of a source line, this will apply heuristics to back up and report
  /// the error at the end of the previous line, which is where the expected
  /// token is supposed to be.
  InFlightDiagnostic emitWrongTokenError(const Twine &message = {});

  /// Encode the specified source location information into an attribute for
  /// attachment to the IR.
  Location getEncodedSourceLocation(SMLoc loc) {
    return state.lex.getEncodedSourceLocation(loc);
  }

  //===--------------------------------------------------------------------===//
  // Token Parsing
  //===--------------------------------------------------------------------===//

  /// Return the current token the parser is inspecting.
  const Token &getToken() const { return state.curToken; }
  StringRef getTokenSpelling() const { return state.curToken.getSpelling(); }

  /// Return the last parsed token.
  const Token &getLastToken() const { return state.lastToken; }

  bool isAtStartOfLine() const {
    if (getLastToken().is(Token::error))
      return true;
    const char *end = getLastToken().getEndLoc().getPointer();
    const char *next = getToken().getLoc().getPointer();
    return StringRef(end, next - end).find_first_of("\r\n") != StringRef::npos;
  }

  /// If the current token has the specified kind, consume it and return true.
  /// If not, return false.
  bool consumeIf(Token::Kind kind) {
    if (state.curToken.isNot(kind))
      return false;
    consumeToken(kind);
    return true;
  }

  /// Advance the current lexer onto the next token.
  void consumeToken() {
    assert(state.curToken.isNot(Token::eof, Token::error) &&
           "shouldn't advance past EOF or errors");
    state.lastToken = state.curToken;
    state.curToken = state.lex.lexToken();
  }

  /// Advance the current lexer onto the next token, asserting what the expected
  /// current token is.  This is preferred to the above method because it leads
  /// to more self-documenting code with better checking.
  void consumeToken(Token::Kind kind) {
    assert(state.curToken.is(kind) && "consumed an unexpected token");
    consumeToken();
  }

  /// Reset the parser to the given lexer position. Resetting the parser/lexer
  /// position does not update 'state.lastToken'. 'state.lastToken' is the
  /// last parsed token, and is used to provide the scope end location for
  /// OperationDefinitions. To ensure the correctness of the end location, the
  /// last consumed token of an OperationDefinition needs to be the last token
  /// belonging to it.
  void resetToken(const char *tokPos) {
    state.lex.resetPointer(tokPos);
    state.curToken = state.lex.lexToken();
  }

  /// Consume the specified token if present and return success.  On failure,
  /// output a diagnostic and return failure.
  ParseResult parseToken(Token::Kind expectedToken, const Twine &message);

  OptionalParseResult parseOptionalInteger(APInt &result);
  OptionalParseResult parseOptionalDecimalInteger(APInt &result);

  /// Parses a quoted string token if present.
  ParseResult parseOptionalString(std::string *string);

  /// Returns true if the current token corresponds to a keyword.
  bool isCurrentTokenAKeyword() const {
    return getToken().isAny(Token::bare_identifier, Token::inttype) ||
           getToken().isKeyword();
  }

  /// Parse a keyword, if present, into 'keyword'.
  ParseResult parseOptionalKeyword(StringRef *keyword);

  /// Parse an optional keyword or string and set instance into 'result'.`
  ParseResult parseOptionalKeywordOrString(std::string *result);

  using Delimiter = AsmParser::Delimiter;
  /// Parse a list of comma-separated items with an optional delimiter.  If a
  /// delimiter is provided, then an empty list is allowed.  If not, then at
  /// least one element will be parsed.
  ParseResult
  parseCommaSeparatedList(Delimiter delimiter,
                          llvm::function_ref<ParseResult()> parseElementFn,
                          StringRef contextMessage = StringRef());

  /// Parse a comma separated list of elements that must have at least one entry
  /// in it.
  ParseResult
  parseCommaSeparatedList(llvm::function_ref<ParseResult()> parseElementFn) {
    return parseCommaSeparatedList(Delimiter::None, parseElementFn);
  }

  ParseResult
  parseCommaSeparatedListUntil(Token::Kind rightToken,
                               llvm::function_ref<ParseResult()> parseElement,
                               bool allowEmptyList = true);

  ParserState &state;
  const ParserConfig &config;
  BIRContext *context;
  Builder builder;

private:
  ParseResult parseIntegerInDimensionList(int64_t &value);
  ParseResult parseXInDimensionList();
  ParseResult parseVectorType(Type &type);
  ParseResult parseName(std::string &name);
  /// Parse a floating point value from a literal.
  ParseResult parseFloatFromLiteral(std::optional<APFloat> &result,
                                    const Token &tok, bool isNegative,
                                    const llvm::fltSemantics &semantics);

  /// Parse a floating point value from an integer literal token.
  ParseResult parseFloatFromIntegerLiteral(std::optional<APFloat> &result,
                                           const Token &tok, bool isNegative,
                                           const llvm::fltSemantics &semantics);

  ParseResult parseNumber(Attribute &attr, Type type = {},
                          Type *resultType = nullptr);
  ParseResult parseArray(Attribute &attr);
  ParseResult parseLocation(Attribute &attr);
  ParseResult parseUInt64(uint64_t &value);

  ParseResult parseOperand(Block &block, Operand &operand);
  ParseResult resolveOperands(InstructionState &state,
                              ArrayRef<Operand> operands);
  std::optional<InstructionName> parseCustomOperationName(StringRef name);
  ParseResult parseCustomOperation(SMLoc nameLoc, Block &block,
                                   InstructionState &state, Instruction *&op,
                                   Type expected = {},
                                   bool isExpression = false);
  ParseResult parseResult(Instruction *op, SMLoc start, Value &result);
  ParseResult parsePrimary(Block &block, Value &value, Type expected,
                           Operand *unresolved);
  ParseResult parseStatement(Block &block, Instruction *&op);
  ParseResult parseStatementImpl(Block &block, Instruction *&op);
  ParseResult parseSuffix(Instruction *op);
  Instruction *create(Block &block, InstructionState &state);
  ParseResult parseOperation(Block &block, SMLoc start, StringRef name,
                             Instruction *&op);

  struct BlockScope;
  BlockScope *blockScope = nullptr;
  Block *getBlockNamed(StringRef name, SMLoc loc);
  llvm::StringMap<Value> inputs;
  SmallVector<std::pair<Instruction *, Location>> locations;
  unsigned depth = 0;
  static constexpr unsigned maxDepth = 256;
};
} // namespace bir::detail

#endif // BIR_LIB_ASMPARSER_PARSER_H
