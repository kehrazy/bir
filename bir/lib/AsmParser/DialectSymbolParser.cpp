//===- DialectSymbolParser.cpp - BIR Dialect Symbol Parser  --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "AsmParserImpl.h"
#include "bir/IR/DialectImplementation.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
using namespace bir::detail;

namespace {
/// This class provides the main implementation of the DialectAsmParser that
/// allows for dialects to parse attributes and types. This allows for dialect
/// hooking into the main BIR parsing logic.
class CustomDialectAsmParser : public AsmParserImpl<DialectAsmParser> {
public:
  CustomDialectAsmParser(StringRef fullSpec, Parser &parser)
      : AsmParserImpl<DialectAsmParser>(parser.getToken().getLoc(), parser),
        fullSpec(fullSpec) {}
  ~CustomDialectAsmParser() override = default;

  /// Returns the full specification of the symbol being parsed. This allows
  /// for using a separate parser if necessary.
  StringRef getFullSymbolSpec() const override { return fullSpec; }

private:
  /// The full symbol specification.
  StringRef fullSpec;
};
} // namespace

///
///   pretty-dialect-sym-body ::= '<' pretty-dialect-sym-contents+ '>'
///   pretty-dialect-sym-contents ::= pretty-dialect-sym-body
///                                  | '(' pretty-dialect-sym-contents+ ')'
///                                  | '[' pretty-dialect-sym-contents+ ']'
///                                  | '{' pretty-dialect-sym-contents+ '}'
///                                  | '[^[<({>\])}\0]+'
///
ParseResult Parser::parseDialectSymbolBody(StringRef &body,
                                           bool &isCodeCompletion) {
  // Symbol bodies are a relatively unstructured format that contains a series
  // of properly nested punctuation, with anything else in the middle. Scan
  // ahead to find it and consume it if successful, otherwise emit an error.
  const char *curPtr = getTokenSpelling().data();

  // Scan over the nested punctuation, bailing out on error and consuming until
  // we find the end. We know that we're currently looking at the '<', so we can
  // go until we find the matching '>' character.
  assert(*curPtr == '<');
  SmallVector<char, 8> nestedPunctuation;
  const char *codeCompleteLoc = state.lex.getCodeCompleteLoc();

  // Functor used to emit an unbalanced punctuation error.
  auto emitPunctError = [&] {
    return emitError() << "unbalanced '" << nestedPunctuation.back()
                       << "' character in pretty dialect name";
  };
  // Functor used to check for unbalanced punctuation.
  auto checkNestedPunctuation = [&](char expectedToken) -> ParseResult {
    if (nestedPunctuation.back() != expectedToken)
      return emitPunctError();
    nestedPunctuation.pop_back();
    return success();
  };
  const char *curBufferEnd = state.lex.getBufferEnd();
  do {
    // Handle code completions, which may appear in the middle of the symbol
    // body.
    if (curPtr == codeCompleteLoc) {
      isCodeCompletion = true;
      nestedPunctuation.clear();
      break;
    }

    if (curBufferEnd == curPtr) {
      if (!nestedPunctuation.empty())
        return emitPunctError();
      return emitError("unexpected nul or EOF in pretty dialect name");
    }

    char c = *curPtr++;
    switch (c) {
    case '\0':
      if (!nestedPunctuation.empty())
        return emitPunctError();
      return emitError("unexpected nul or EOF in pretty dialect name");
    case '<':
    case '[':
    case '(':
    case '{':
      nestedPunctuation.push_back(c);
      continue;

    case '-':
      // The sequence `->` is treated as special token.
      if (curPtr != curBufferEnd && *curPtr == '>')
        ++curPtr;
      continue;

    case '>':
      if (failed(checkNestedPunctuation('<')))
        return failure();
      break;
    case ']':
      if (failed(checkNestedPunctuation('[')))
        return failure();
      break;
    case ')':
      if (failed(checkNestedPunctuation('(')))
        return failure();
      break;
    case '}':
      if (failed(checkNestedPunctuation('{')))
        return failure();
      break;
    case '"': {
      // Dispatch to the lexer to lex past strings.
      resetToken(curPtr - 1);
      curPtr = state.curToken.getEndLoc().getPointer();

      // Handle code completions, which may appear in the middle of the symbol
      // body.
      if (state.curToken.isCodeCompletion()) {
        isCodeCompletion = true;
        nestedPunctuation.clear();
        break;
      }

      // Otherwise, ensure this token was actually a string.
      if (state.curToken.isNot(Token::string))
        return failure();
      break;
    }

    default:
      continue;
    }
  } while (!nestedPunctuation.empty());

  // Ok, we succeeded, remember where we stopped, reset the lexer to know it is
  // consuming all this stuff, and return.
  resetToken(curPtr);

  unsigned length = curPtr - body.begin();
  body = StringRef(body.data(), length);
  return success();
}

/// Parse an extended dialect symbol.
template <typename Symbol, typename SymbolAliasMap, typename CreateFn>
static Symbol parseExtendedSymbol(Parser &p, SymbolAliasMap &aliases,
                                  CreateFn &&createSymbol) {
  Token tok = p.getToken();

  StringRef identifier = tok.getSpelling().drop_front();
  if (tok.isCodeCompletion())
    return p.codeCompleteDialectSymbol(aliases);

  // Parse the dialect namespace.
  SMLoc loc = p.getToken().getLoc();
  p.consumeToken();

  // Check to see if this is a pretty name.
  auto [dialectName, symbolData] = identifier.split('.');
  bool isPrettyName = !symbolData.empty() || identifier.back() == '.';

  // Check to see if the symbol has trailing data, i.e. has an immediately
  // following '<'.
  bool hasTrailingData =
      p.getToken().is(Token::less) &&
      identifier.bytes_end() == p.getTokenSpelling().bytes_begin();

  // If there is no '<' token following this, and if the typename contains no
  // dot, then we are parsing a symbol alias.
  if (!hasTrailingData && !isPrettyName) {
    // Check for an alias for this type.
    auto aliasIt = aliases.find(identifier);
    if (aliasIt == aliases.end())
      return (p.emitWrongTokenError("undefined symbol alias id '" + identifier +
                                    "'"),
              Symbol());
    if (auto *asmState = p.state.asmState) {
      if constexpr (std::is_same_v<Symbol, Type>)
        asmState->addTypeAliasUses(identifier, tok.getLocRange());
      else
        asmState->addAttrAliasUses(identifier, tok.getLocRange());
    }
    return aliasIt->second;
  }

  // If this isn't an alias, we are parsing a dialect-specific symbol. If the
  // name contains a dot, then this is the "pretty" form. If not, it is the
  // verbose form that looks like <...>.
  if (!isPrettyName) {
    // Point the symbol data to the end of the dialect name to start.
    symbolData = StringRef(dialectName.end(), 0);

    // Parse the body of the symbol.
    bool isCodeCompletion = false;
    if (p.parseDialectSymbolBody(symbolData, isCodeCompletion))
      return {};
    symbolData = symbolData.drop_front();

    // If the body contained a code completion it won't have the trailing `>`
    // token, so don't drop it.
    if (!isCodeCompletion)
      symbolData = symbolData.drop_back();
  } else {
    loc = SMLoc::getFromPointer(symbolData.data());

    // If the dialect's symbol is followed immediately by a <, then lex the body
    // of it into prettyName.
    if (hasTrailingData && p.parseDialectSymbolBody(symbolData))
      return {};
  }

  return createSymbol(dialectName, symbolData, loc);
}

Attribute Parser::parseExtendedAttr(Type type) {
  return parseExtendedSymbol<Attribute>(
      *this, state.symbols.attributeAliasDefinitions,
      [&](StringRef dialectName, StringRef symbolData, SMLoc loc) -> Attribute {
        // Temporarily reset the lexer to let the dialect parse the attribute.
        const char *curLexerPos = getToken().getLoc().getPointer();
        llvm::scope_exit restore([&] { resetToken(curLexerPos); });
        resetToken(symbolData.data());
        CustomDialectAsmParser customParser(symbolData, *this);
        std::string name = (dialectName + "." + getTokenSpelling()).str();
        auto parse = config.getRegistry()
                         ? config.getRegistry()->getAttributeParser(name)
                         : nullptr;
        if (!parse) {
          emitError(loc, "unknown attribute '#") << name << "'";
          return {};
        }
        consumeToken();
        Attribute result = parse(customParser, type);
        if (!result || customParser.didEmitError())
          return {};
        if (getLastToken().getEndLoc().getPointer() != symbolData.end()) {
          emitError("unexpected token in dialect attribute");
          return {};
        }
        return result;
      });
}

Type Parser::parseExtendedType() {
  return parseExtendedSymbol<Type>(
      *this, state.symbols.typeAliasDefinitions,
      [&](StringRef dialectName, StringRef symbolData, SMLoc loc) -> Type {
        // Temporarily reset the lexer to let the dialect parse the type.
        const char *curLexerPos = getToken().getLoc().getPointer();
        llvm::scope_exit restore([&] { resetToken(curLexerPos); });
        resetToken(symbolData.data());
        CustomDialectAsmParser customParser(symbolData, *this);
        std::string name = (dialectName + "." + getTokenSpelling()).str();
        auto parse = config.getRegistry()
                         ? config.getRegistry()->getTypeParser(name)
                         : nullptr;
        if (!parse) {
          emitError(loc, "unknown type '!") << name << "'";
          return {};
        }
        consumeToken();
        Type result = parse(customParser);
        if (!result || customParser.didEmitError())
          return {};
        if (getLastToken().getEndLoc().getPointer() != symbolData.end()) {
          emitError("unexpected token in dialect type");
          return {};
        }
        return result;
      });
}

//===----------------------------------------------------------------------===//
// bir::parseAttribute/parseType
//===----------------------------------------------------------------------===//

/// Parses a symbol, of type 'T', and returns it if parsing was successful. If
/// parsing failed, nullptr is returned.
template <typename T, typename ParserFn>
static T parseSymbol(StringRef inputStr, const ParserConfig &config,
                     size_t *numReadOut, bool isKnownNullTerminated,
                     ParserFn &&parserFn) {
  // Set the buffer name to the string being parsed, so that it appears in error
  // diagnostics.
  auto memBuffer =
      isKnownNullTerminated
          ? llvm::MemoryBuffer::getMemBuffer(inputStr,
                                             /*BufferName=*/inputStr)
          : llvm::MemoryBuffer::getMemBufferCopy(inputStr,
                                                 /*BufferName=*/inputStr);
  llvm::SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(std::move(memBuffer), SMLoc());
  SymbolState aliasState;
  ParserState state(sourceMgr, config, aliasState, /*asmState=*/nullptr,
                    /*codeCompleteContext=*/nullptr);
  Parser parser(state);

  T symbol = parserFn(parser);
  if (!symbol)
    return T();

  // Provide the number of bytes that were read.
  Token endTok = parser.getToken();
  size_t numRead =
      endTok.getLoc().getPointer() -
      sourceMgr.getMemoryBuffer(sourceMgr.getMainFileID())->getBufferStart();
  if (numReadOut) {
    *numReadOut = numRead;
  } else if (numRead != inputStr.size()) {
    parser.emitError(endTok.getLoc()) << "found trailing characters: '"
                                      << inputStr.drop_front(numRead) << "'";
    return T();
  }
  return symbol;
}

Attribute bir::parseAttribute(StringRef attrStr, BIRContext *context, Type type,
                              size_t *numRead, bool isKnownNullTerminated) {
  return parseSymbol<Attribute>(
      attrStr, ParserConfig(context), numRead, isKnownNullTerminated,
      [type](Parser &parser) { return parser.parseAttribute(type); });
}
Type bir::parseType(StringRef typeStr, BIRContext *context, size_t *numRead,
                    bool isKnownNullTerminated) {
  return parseSymbol<Type>(typeStr, ParserConfig(context), numRead,
                           isKnownNullTerminated,
                           [](Parser &parser) { return parser.parseType(); });
}

Attribute bir::parseAttribute(StringRef attrStr, const ParserConfig &config) {
  return parseSymbol<Attribute>(
      attrStr, config, nullptr, /*isKnownNullTerminated=*/false,
      [](Parser &parser) { return parser.parseAttribute(); });
}

Type bir::parseType(StringRef typeStr, const ParserConfig &config) {
  return parseSymbol<Type>(typeStr, config, nullptr,
                           /*isKnownNullTerminated=*/false,
                           [](Parser &parser) { return parser.parseType(); });
}
