//===- BuiltinTypes.h - Built-in expression types ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINTYPES_H
#define BIR_IR_BUILTINTYPES_H

#include "bir/IR/Types.h"

namespace bir {
namespace detail {
struct IntegerTypeStorage;
} // namespace detail

/// A fixed-width bit string. Signedness is a property of the operation.
class IntegerType
    : public Type::TypeBase<IntegerType, detail::IntegerTypeStorage> {
public:
  using Base::Base;
  static IntegerType get(BIRContext *context, unsigned width);
  unsigned getWidth() const;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::IntegerType)

#endif // BIR_IR_BUILTINTYPES_H
