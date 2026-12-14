//===- BuiltinAttributes.h - Built-in attributes ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINATTRIBUTES_H
#define BIR_IR_BUILTINATTRIBUTES_H

#include "bir/IR/Attributes.h"
#include "bir/IR/BuiltinTypes.h"
#include "llvm/ADT/APInt.h"
#include "llvm/ADT/Twine.h"

namespace bir {
namespace detail {
struct IntegerAttrStorage;
struct StringAttrStorage;
} // namespace detail

class IntegerAttr : public Attribute::AttrBase<IntegerAttr, Attribute,
                                               detail::IntegerAttrStorage> {
public:
  using Base::Base;
  using ValueType = APInt;
  static IntegerAttr get(Type type, const APInt &value);
  static IntegerAttr get(Type type, int64_t value);

  IntegerType getType() const;
  const APInt &getValue() const;
  int64_t getInt() const;
};

class StringAttr : public Attribute::AttrBase<StringAttr, Attribute,
                                              detail::StringAttrStorage> {
public:
  using Base::Base;
  using ValueType = StringRef;
  static StringAttr get(BIRContext *context, const Twine &twine);
  static StringAttr get(const Twine &twine, Type type);

  Type getType() const;
  StringRef getValue() const;
  operator StringRef() const { return getValue(); }
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::IntegerAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::StringAttr)

#endif // BIR_IR_BUILTINATTRIBUTES_H
