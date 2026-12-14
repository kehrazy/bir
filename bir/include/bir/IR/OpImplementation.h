//===- OpImplementation.h - Assembly parser and printer ---------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OPIMPLEMENTATION_H
#define BIR_IR_OPIMPLEMENTATION_H

#include "bir/IR/Location.h"
#include "bir/IR/OpDefinition.h"
#include "bir/IR/ValueRange.h"
#include "llvm/Support/SMLoc.h"
#include "llvm/Support/raw_ostream.h"

namespace bir {
using llvm::SMLoc;
class Builder;

/// Common assembly primitives for custom attribute and type syntax.
class AsmParser {
public:
  virtual ~AsmParser() = default;
  virtual BIRContext *getContext() const = 0;
  virtual Builder &getBuilder() const = 0;
  virtual ParseResult
  parseArrowTypeList(llvm::SmallVectorImpl<Type> &result) = 0;
  virtual ParseResult
  parseOptionalArrowTypeList(llvm::SmallVectorImpl<Type> &result) = 0;
  virtual ParseResult parseAttribute(Attribute &attr) = 0;
  virtual ParseResult parseType(Type &type) = 0;
  virtual OptionalParseResult parseOptionalType(Type &type) = 0;
  virtual ParseResult parseTypeList(llvm::SmallVectorImpl<Type> &types) = 0;
  virtual ParseResult
  parseTypeListParens(llvm::SmallVectorImpl<Type> &types) = 0;

  /// Return the location of the original name token.
  virtual SMLoc getNameLoc() const = 0;

  //===--------------------------------------------------------------------===//
  // Utilities
  //===--------------------------------------------------------------------===//

  /// Emit a diagnostic at the specified location and return failure.
  virtual InFlightDiagnostic emitError(SMLoc loc,
                                       const Twine &message = {}) = 0;

  InFlightDiagnostic emitError(const Twine &message) {
    return emitError(getCurrentLocation(), message);
  }

  /// Get the location of the next token and store it into the argument.  This
  /// always succeeds.
  virtual SMLoc getCurrentLocation() = 0;
  ParseResult getCurrentLocation(SMLoc *loc) {
    *loc = getCurrentLocation();
    return success();
  }

  /// Re-encode the given source location as an BIR location and return it.
  /// Note: This method should only be used when a `Location` is necessary, as
  /// the encoding process is not efficient.
  virtual Location getEncodedSourceLoc(SMLoc loc) = 0;

  //===--------------------------------------------------------------------===//
  // Token Parsing
  //===--------------------------------------------------------------------===//

  /// Parse a '->' token.
  virtual ParseResult parseArrow() = 0;

  /// Parse a '->' token if present
  virtual ParseResult parseOptionalArrow() = 0;

  /// Parse a `{` token.
  virtual ParseResult parseLBrace() = 0;

  /// Parse a `{` token if present.
  virtual ParseResult parseOptionalLBrace() = 0;

  /// Parse a `}` token.
  virtual ParseResult parseRBrace() = 0;

  /// Parse a `}` token if present.
  virtual ParseResult parseOptionalRBrace() = 0;

  /// Parse a `:` token.
  virtual ParseResult parseColon() = 0;

  /// Parse a `:` token if present.
  virtual ParseResult parseOptionalColon() = 0;

  /// Parse a `,` token.
  virtual ParseResult parseComma() = 0;

  /// Parse a `,` token if present.
  virtual ParseResult parseOptionalComma() = 0;

  /// Parse a `=` token.
  virtual ParseResult parseEqual() = 0;

  /// Parse a `=` token if present.
  virtual ParseResult parseOptionalEqual() = 0;

  /// Parse a '<' token.
  virtual ParseResult parseLess() = 0;

  /// Parse a '<' token if present.
  virtual ParseResult parseOptionalLess() = 0;

  /// Parse a '>' token.
  virtual ParseResult parseGreater() = 0;

  /// Parse a '>' token if present.
  virtual ParseResult parseOptionalGreater() = 0;

  /// Parse a '?' token.
  virtual ParseResult parseQuestion() = 0;

  /// Parse a '?' token if present.
  virtual ParseResult parseOptionalQuestion() = 0;

  /// Parse a '+' token.
  virtual ParseResult parsePlus() = 0;

  /// Parse a '+' token if present.
  virtual ParseResult parseOptionalPlus() = 0;

  /// Parse a '/' token.
  virtual ParseResult parseSlash() = 0;

  /// Parse a '/' token if present.
  virtual ParseResult parseOptionalSlash() = 0;

  /// Parse a '-' token.
  virtual ParseResult parseMinus() = 0;

  /// Parse a '-' token if present.
  virtual ParseResult parseOptionalMinus() = 0;

  /// Parse a '*' token.
  virtual ParseResult parseStar() = 0;

  /// Parse a '*' token if present.
  virtual ParseResult parseOptionalStar() = 0;

  /// Parse a '|' token.
  virtual ParseResult parseVerticalBar() = 0;

  /// Parse a '|' token if present.
  virtual ParseResult parseOptionalVerticalBar() = 0;

  /// Parse a quoted string token.
  ParseResult parseString(std::string *string) {
    auto loc = getCurrentLocation();
    if (parseOptionalString(string))
      return emitError(loc, "expected string");
    return success();
  }

  /// Parse a quoted string token if present.
  virtual ParseResult parseOptionalString(std::string *string) = 0;

  /// Parse a `(` token.
  virtual ParseResult parseLParen() = 0;

  /// Parse a `(` token if present.
  virtual ParseResult parseOptionalLParen() = 0;

  /// Parse a `)` token.
  virtual ParseResult parseRParen() = 0;

  /// Parse a `)` token if present.
  virtual ParseResult parseOptionalRParen() = 0;

  /// Parse a `[` token.
  virtual ParseResult parseLSquare() = 0;

  /// Parse a `[` token if present.
  virtual ParseResult parseOptionalLSquare() = 0;

  /// Parse a `]` token.
  virtual ParseResult parseRSquare() = 0;

  /// Parse a `]` token if present.
  virtual ParseResult parseOptionalRSquare() = 0;

  /// Parse a `...` token.
  virtual ParseResult parseEllipsis() = 0;

  /// Parse a `...` token if present;
  virtual ParseResult parseOptionalEllipsis() = 0;

  /// Parse a given keyword.
  ParseResult parseKeyword(StringRef keyword) {
    return parseKeyword(keyword, "");
  }
  virtual ParseResult parseKeyword(StringRef keyword, const Twine &msg) = 0;

  /// Parse a keyword into 'keyword'.
  ParseResult parseKeyword(StringRef *keyword) {
    auto loc = getCurrentLocation();
    if (parseOptionalKeyword(keyword))
      return emitError(loc, "expected valid keyword");
    return success();
  }

  /// Parse the given keyword if present.
  virtual ParseResult parseOptionalKeyword(StringRef keyword) = 0;

  /// Parse a keyword, if present, into 'keyword'.
  virtual ParseResult parseOptionalKeyword(StringRef *keyword) = 0;
};

/// Custom operation parsers receive the input immediately after the mnemonic.
class OpAsmParser : public AsmParser {
public:
  virtual ParseResult parseOperand(Value &value, Type expected = {}) = 0;
  virtual ParseResult
  parseOperandList(llvm::SmallVectorImpl<Value> &operands) = 0;
  virtual OptionalParseResult parseOptionalOperand(Value &operand) = 0;
  virtual ParseResult parseRegion(Region &region) = 0;
  virtual OptionalParseResult parseOptionalRegion(Region &region) = 0;
  virtual OptionalParseResult
  parseOptionalRegion(std::unique_ptr<Region> &region) = 0;
  virtual ParseResult parseOptionalAttrDict(NamedAttrList &result) = 0;
  virtual bool isEndOfStatement() const = 0;
  virtual Type getExpectedType() const = 0;
};

namespace detail {
ParseResult parseOptionalOperandInto(OpAsmParser &parser,
                                     llvm::SmallVectorImpl<Value> &operands);
ParseResult parseOptionalTypeInto(AsmParser &parser,
                                  llvm::SmallVectorImpl<Type> &types);
} // namespace detail

class AsmPrinter {
public:
  /// This class contains the internal default implementation of the base
  /// printer methods.
  class Impl;

  /// Initialize the printer with the given internal implementation.
  AsmPrinter(Impl &impl) : impl(&impl) {}
  virtual ~AsmPrinter();

  /// Return the raw output stream used by this printer.
  virtual raw_ostream &getStream() const;

  virtual void printNewline();
  virtual void increaseIndent();
  virtual void decreaseIndent();

  /// Print the given integer value. This is useful to force a uint8_t/int8_t to
  /// be printed as an integer instead of a char.
  template <typename IntT,
            typename = std::enable_if_t<std::is_integral_v<IntT>>>
  void printInteger(IntT value) {
    // Handle int8_t/uint8_t specially to avoid printing as char
    if constexpr (std::is_same_v<IntT, int8_t> ||
                  std::is_same_v<IntT, uint8_t>) {
      getStream() << static_cast<int>(value);
    } else {
      getStream() << value;
    }
  }

  virtual void printType(Type type);
  virtual void printAttribute(Attribute attr);
  virtual void printAttributeWithoutType(Attribute attr);

  /// Print the given string as a keyword, or a quoted and escaped string if it
  /// has any special or non-printable characters in it.
  virtual void printKeywordOrString(StringRef keyword);

  /// Print the given string as a quoted string, escaping any special or
  /// non-printable characters in it.
  virtual void printString(StringRef string);

  /// Print an optional arrow followed by a type list.
  template <typename TypeRange>
  void printOptionalArrowTypeList(TypeRange &&types) {
    if (types.begin() != types.end())
      printArrowTypeList(types);
  }
  template <typename TypeRange>
  void printArrowTypeList(TypeRange &&types) {
    auto &os = getStream() << " -> ";

    bool wrapped = !llvm::hasSingleElement(types);
    if (wrapped)
      os << '(';
    llvm::interleaveComma(types, *this);
    if (wrapped)
      os << ')';
  }

  /// Print the two given type ranges in a functional form.
  template <typename InputRangeT, typename ResultRangeT>
  void printFunctionalType(InputRangeT &&inputs, ResultRangeT &&results) {
    auto &os = getStream();
    os << '(';
    llvm::interleaveComma(inputs, *this);
    os << ')';
    printArrowTypeList(results);
  }

protected:
  AsmPrinter() = default;

private:
  AsmPrinter(const AsmPrinter &) = delete;
  void operator=(const AsmPrinter &) = delete;

  /// The internal implementation of the printer.
  Impl *impl{nullptr};
};

template <typename AsmPrinterT,
          typename =
              std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, Type type) {
  p.printType(type);
  return p;
}

template <typename AsmPrinterT,
          typename =
              std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, Attribute attr) {
  p.printAttribute(attr);
  return p;
}
// Print `int8_t`/`uint8_t` numerically instead of reaching `raw_ostream`'s
// character overloads. Plain `char` is still printed as a character.
template <typename AsmPrinterT,
          typename =
              std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, int8_t value) {
  p.printInteger(value);
  return p;
}
template <typename AsmPrinterT,
          typename =
              std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, uint8_t value) {
  p.printInteger(value);
  return p;
}

template <
    typename AsmPrinterT, typename T,
    std::enable_if_t<!std::is_convertible<T &, Value &>::value &&
                         !std::is_convertible<T &, Type &>::value &&
                         !std::is_convertible<T &, Attribute &>::value &&
                         !std::is_convertible<T &, ValueRange>::value &&
                         !llvm::is_one_of<T, bool, int8_t, uint8_t>::value,
                     T> * = nullptr,
    typename =
        std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, const T &other) {
  p.getStream() << other;
  return p;
}

template <typename AsmPrinterT,
          typename =
              std::enable_if_t<std::is_base_of<AsmPrinter, AsmPrinterT>::value>>
inline AsmPrinterT &operator<<(AsmPrinterT &p, bool value) {
  return p << (value ? StringRef("true") : "false");
}
/// Operations control their own syntax. The printer handles nested operands.
class OpAsmPrinter : public AsmPrinter {
public:
  using AsmPrinter::AsmPrinter;
  ~OpAsmPrinter() override;
  /// The enclosing expression may already determine the type of this operand.
  virtual void printOperand(Value value, Type expected = {}) = 0;
  virtual Type getExpectedType() const = 0;
  void printOpName(Instruction *op);
  void printOperands(OperandRange operands);
  void printOptionalAttrDict(ArrayRef<NamedAttribute> attrs,
                             ArrayRef<StringRef> elidedAttrs = {});
  void printRegion(Region &region, bool printBlockTerminators = true);
  /// Print a left-associative binary expression, preserving the grouping of
  /// both operands even for mathematically associative operators.
  void printBinaryOp(Value lhs, StringRef symbol, Value rhs,
                     unsigned precedence);
  virtual void printCustomOrGenericOp(Instruction *op) = 0;
  virtual void printGenericOp(Instruction *op, bool printOpName = true) = 0;
  virtual void printOptionalLocationSpecifier(Location loc) = 0;
  /// Print an operation as a named function of its operand expressions.
  void printFunctionalOp(Instruction *op);

  void printFunctionalType(Instruction *op);
  using AsmPrinter::printFunctionalType;

private:
  SmallVector<StringRef> defaultDialectStack{""};
};

inline OpAsmPrinter &operator<<(OpAsmPrinter &p, Value value) {
  p.printOperand(value);
  return p;
}

inline OpAsmPrinter &operator<<(OpAsmPrinter &p, OperandRange values) {
  p.printOperands(values);
  return p;
}
} // namespace bir

#include "bir/IR/OpAsmInterface.h.inc"

#endif // BIR_IR_OPIMPLEMENTATION_H
