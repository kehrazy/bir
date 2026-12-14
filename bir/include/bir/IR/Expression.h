//===- Expression.h - Expression trees --------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_EXPRESSION_H
#define BIR_IR_EXPRESSION_H

#include "bir/IR/Object.h"
#include <cstdint>

namespace bir {
class Builder;
class Expr;

/// A reference to a child in a native operation. Resolve it through the parent
/// expression to recover the context.
class Operand {
  explicit Operand(uint32_t index) : index(index) {}

  uint32_t index;

  friend class BIRContext;
  friend class Expr;
};

/// A resolved expression in an append-only context. Only an operation's
/// operands need to be stored as indices. A client can keep the resolved view
/// while constructing other expressions.
class Expr {
public:
  Expr() = default;
  Expr(std::nullptr_t) {}

  explicit operator bool() const { return context != nullptr; }
  bool operator==(Expr other) const {
    return context == other.context && operand.index == other.operand.index;
  }
  bool operator!=(Expr other) const { return !(*this == other); }

  BIRContext *getContext() const { return context; }
  Object getObject() const;

  /// Resolve an operand of this expression.
  Expr resolve(Operand child) const {
    assert(child.index < operand.index &&
           "expected a child of this expression");
    return Expr(context, child);
  }

private:
  Expr(BIRContext *context, Operand operand)
      : context(context), operand(operand) {}

  BIRContext *context = nullptr;
  Operand operand{0};

  friend class BIRContext;
  friend class Builder;
};
} // namespace bir

namespace llvm {
template <>
struct simplify_type<bir::Expr> {
  using SimpleType = bir::Object;
  static SimpleType getSimplifiedValue(bir::Expr expr) {
    return expr ? expr.getObject() : nullptr;
  }
};

template <>
struct simplify_type<const bir::Expr> : simplify_type<bir::Expr> {};
} // namespace llvm

#endif // BIR_IR_EXPRESSION_H
