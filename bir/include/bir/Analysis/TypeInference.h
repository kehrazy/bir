//===- TypeInference.h - Use-based type inference ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ANALYSIS_TYPEINFERENCE_H
#define BIR_ANALYSIS_TYPEINFERENCE_H

#include "bir/Analysis/SSA.h"

namespace bir {
class StackAnalysis;
struct StackObject;

/// The observed type is exact. Roles describe uses, which may disagree
/// about the interpretation of a bit string without changing its width.
struct InferredType {
  enum Role { Address = 1, Signed = 2, Unsigned = 4 };
  Type type;
  unsigned roles;
  bool hasRole(Role role) const { return roles & role; }
};

/// Infer roles from typed BIR operations and propagate them through
/// transparent copies and successor operands. Never change a BIR type.
class TypeInference {
public:
  explicit TypeInference(const SSAInfo &ssa,
                         const StackAnalysis *stack = nullptr);
  /// Roles observed on loads of this stack object, across its lifetimes.
  InferredType getType(const StackObject &object) const;
  InferredType getType(Value value) const {
    return {value.getType(), expressions.lookup(value)};
  }
  InferredType getType(SSAValue def) const {
    return {def.getType(), definitions.lookup(def)};
  }
  void print(raw_ostream &os) const;

private:
  const SSAInfo &ssa;
  llvm::DenseMap<Value, unsigned> expressions;
  llvm::DenseMap<SSAValue, unsigned> definitions;
  llvm::DenseMap<const StackObject *, unsigned> locals;
};
} // namespace bir

#endif // BIR_ANALYSIS_TYPEINFERENCE_H
