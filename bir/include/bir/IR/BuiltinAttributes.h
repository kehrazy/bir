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
#include <optional>

namespace bir {
namespace detail {
template <typename Element>
struct ArrayAttrStorage;
struct FloatAttrStorage;
struct IntegerAttrStorage;
struct StringAttrStorage;
} // namespace detail

/// An attribute whose presence is its only value.
class UnitAttr
    : public Attribute::AttrBase<UnitAttr, Attribute, AttributeStorage> {
public:
  using Base::Base;
};

class DenseI32ArrayAttr
    : public Attribute::AttrBase<DenseI32ArrayAttr, Attribute,
                                 detail::ArrayAttrStorage<int32_t>> {
public:
  using Base::Base;
  using ValueType = ArrayRef<int32_t>;
  static DenseI32ArrayAttr get(BIRContext *context, ArrayRef<int32_t> values);
  operator ArrayRef<int32_t>() const { return asArrayRef(); }
  ArrayRef<int32_t> asArrayRef() const;
};

class DenseI64ArrayAttr
    : public Attribute::AttrBase<DenseI64ArrayAttr, Attribute,
                                 detail::ArrayAttrStorage<int64_t>> {
public:
  using Base::Base;
  using ValueType = ArrayRef<int64_t>;
  static DenseI64ArrayAttr get(BIRContext *context, ArrayRef<int64_t> values);
  operator ArrayRef<int64_t>() const { return asArrayRef(); }
  ArrayRef<int64_t> asArrayRef() const;
};

class FloatAttr : public Attribute::AttrBase<FloatAttr, Attribute,
                                             detail::FloatAttrStorage> {
public:
  using Base::Base;
  using ValueType = APFloat;
  static FloatAttr get(FloatType type, const APFloat &value);
  static FloatAttr get(FloatType type, double value);

  FloatType getType() const;
  const APFloat &getValue() const;
};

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

/// Return the scalar type of an integer or floating-point literal.
Type getLiteralType(Attribute value);

class StringAttr : public Attribute::AttrBase<StringAttr, Attribute,
                                              detail::StringAttrStorage> {
public:
  using Base::Base;
  using ValueType = StringRef;
  static StringAttr get(BIRContext *context, const Twine &twine);
  static StringAttr get(const Twine &twine, Type type);

  Type getType() const;
  StringRef getValue() const;
  bool empty() const { return getValue().empty(); }
  operator StringRef() const { return getValue(); }
};
/// An immutable, sorted set of named attributes.
class DictionaryAttr
    : public Attribute::AttrBase<DictionaryAttr, Attribute,
                                 detail::ArrayAttrStorage<NamedAttribute>> {
public:
  using Base::Base;
  using ValueType = ArrayRef<NamedAttribute>;
  using iterator = ValueType::iterator;

  static DictionaryAttr get(BIRContext *context,
                            ArrayRef<NamedAttribute> value = {});
  static DictionaryAttr getWithSorted(BIRContext *context,
                                      ArrayRef<NamedAttribute> value);
  static bool sort(ArrayRef<NamedAttribute> value,
                   llvm::SmallVectorImpl<NamedAttribute> &storage);
  static bool sortInPlace(llvm::SmallVectorImpl<NamedAttribute> &array);
  static std::optional<NamedAttribute>
  findDuplicate(llvm::SmallVectorImpl<NamedAttribute> &array,
                bool sorted = false);

  ArrayRef<NamedAttribute> getValue() const;
  Attribute get(StringRef name) const;
  Attribute get(StringAttr name) const;
  std::optional<NamedAttribute> getNamed(StringRef name) const;
  std::optional<NamedAttribute> getNamed(StringAttr name) const;
  bool contains(StringRef name) const;
  bool contains(StringAttr name) const;
  iterator begin() const;
  iterator end() const;
  size_t size() const;
  bool empty() const { return getValue().empty(); }
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::DenseI32ArrayAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::DenseI64ArrayAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::DictionaryAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::FloatAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::IntegerAttr)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::StringAttr)

#endif // BIR_IR_BUILTINATTRIBUTES_H
