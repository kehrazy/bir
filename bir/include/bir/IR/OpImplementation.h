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
#include "llvm/Support/raw_ostream.h"

namespace bir {
/// Common assembly primitives for custom attribute and type syntax.
class AsmParser {
public:
  virtual ~AsmParser() = default;
  virtual BIRContext *getContext() const = 0;
  virtual LogicalResult parseAttribute(Attribute &attr) = 0;
  virtual LogicalResult parseType(Type &type) = 0;
  virtual LogicalResult parseKeyword(StringRef keyword) = 0;
  virtual bool parseOptionalKeyword(StringRef keyword) = 0;
  virtual InFlightDiagnostic emitError(const Twine &message) = 0;

  LogicalResult parseLParen() { return parseKeyword("("); }
  LogicalResult parseRParen() { return parseKeyword(")"); }
  LogicalResult parseColon() { return parseKeyword(":"); }
  LogicalResult parseLess() { return parseKeyword("<"); }
  LogicalResult parseGreater() { return parseKeyword(">"); }
  LogicalResult parseEqual() { return parseKeyword("="); }
  LogicalResult parseComma() { return parseKeyword(","); }
  bool parseOptionalComma() { return parseOptionalKeyword(","); }
  LogicalResult parseLSquare() { return parseKeyword("["); }
  LogicalResult parseRSquare() { return parseKeyword("]"); }
};

/// Custom operation parsers receive the input immediately after the mnemonic.
class OpAsmParser : public AsmParser {
public:
  virtual LogicalResult parseOperand(Value &value, Type expected = {}) = 0;
  virtual LogicalResult
  parseOperandList(llvm::SmallVectorImpl<Value> &operands) = 0;
  virtual LogicalResult parseRegion(Region &region) = 0;
  virtual bool isEndOfStatement() const = 0;
  virtual Type getExpectedType() const = 0;
};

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
  void printOperands(OperandRange operands);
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
