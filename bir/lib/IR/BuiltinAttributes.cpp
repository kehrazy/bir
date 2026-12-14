//===- BuiltinAttributes.cpp - Built-in attributes ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/InstructionSupport.h"
#include "llvm/ADT/APFloat.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::ArrayAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::TypeAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::SymbolRefAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::DenseI32ArrayAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::DenseI64ArrayAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::DictionaryAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::FloatAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::IntegerAttr)
MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::StringAttr)

namespace bir::detail {
template <typename Element>
struct ArrayAttrStorage : AttributeStorage {
  using KeyTy = ArrayRef<Element>;
  explicit ArrayAttrStorage(KeyTy value) : value(value) {}
  bool operator==(KeyTy other) const { return value == other; }
  static llvm::hash_code hashKey(KeyTy key) {
    return llvm::hash_combine_range(key.begin(), key.end());
  }
  static ArrayAttrStorage *construct(AttributeStorageAllocator &allocator,
                                     KeyTy key) {
    return new (allocator.allocate<ArrayAttrStorage>())
        ArrayAttrStorage(allocator.copyInto(key));
  }
  KeyTy value;
};

struct TypeAttrStorage : AttributeStorage {
  using KeyTy = Type;
  explicit TypeAttrStorage(Type value) : value(value) {}
  bool operator==(KeyTy key) const { return key == value; }
  static TypeAttrStorage *construct(AttributeStorageAllocator &allocator,
                                    KeyTy key) {
    return new (allocator.allocate<TypeAttrStorage>()) TypeAttrStorage(key);
  }
  Type value;
};

struct SymbolRefAttrStorage : AttributeStorage {
  using KeyTy = std::pair<StringAttr, ArrayRef<FlatSymbolRefAttr>>;
  SymbolRefAttrStorage(StringAttr root, ArrayRef<FlatSymbolRefAttr> nested)
      : root(root), nested(nested) {}
  bool operator==(const KeyTy &key) const {
    return root == key.first && nested == key.second;
  }
  static llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second);
  }
  static SymbolRefAttrStorage *construct(AttributeStorageAllocator &allocator,
                                         const KeyTy &key) {
    return new (allocator.allocate<SymbolRefAttrStorage>())
        SymbolRefAttrStorage(key.first, allocator.copyInto(key.second));
  }
  StringAttr root;
  ArrayRef<FlatSymbolRefAttr> nested;
};

struct FloatAttrStorage : AttributeStorage {
  using KeyTy = std::pair<FloatType, APFloat>;

  FloatAttrStorage(FloatType type, const APFloat &value)
      : type(type), value(value) {}
  bool operator==(const KeyTy &key) const {
    // Preserve signed zeros and NaN payloads when uniquing constants.
    return type == key.first && value.bitwiseIsEqual(key.second);
  }
  static llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second.bitcastToAPInt());
  }
  static FloatAttrStorage *construct(AttributeStorageAllocator &allocator,
                                     const KeyTy &key) {
    return new (allocator.allocate<FloatAttrStorage>())
        FloatAttrStorage(key.first, key.second);
  }
  FloatType type;
  APFloat value;
};

struct IntegerAttrStorage : AttributeStorage {
  using KeyTy = std::pair<Type, APInt>;

  IntegerAttrStorage(Type type, const APInt &value)
      : type(type), value(value) {}
  bool operator==(const KeyTy &key) const {
    return type == key.first && value == key.second;
  }
  static llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second);
  }
  static IntegerAttrStorage *construct(AttributeStorageAllocator &allocator,
                                       const KeyTy &key) {
    return new (allocator.allocate<IntegerAttrStorage>())
        IntegerAttrStorage(key.first, key.second);
  }

  Type type;
  APInt value;
};

struct StringAttrStorage : public AttributeStorage {
  StringAttrStorage(StringRef value, Type type) : type(type), value(value) {}

  using KeyTy = std::pair<StringRef, Type>;
  bool operator==(const KeyTy &key) const {
    return value == key.first && type == key.second;
  }
  static ::llvm::hash_code hashKey(const KeyTy &key) {
    return llvm::hash_combine(key.first, key.second);
  }

  static StringAttrStorage *construct(AttributeStorageAllocator &allocator,
                                      const KeyTy &key) {
    return new (allocator.allocate<StringAttrStorage>())
        StringAttrStorage(allocator.copyInto(key.first), key.second);
  }
  Type type;
  StringRef value;
};
} // namespace bir::detail

ArrayAttr ArrayAttr::get(BIRContext *context, ArrayRef<Attribute> values) {
  return Base::get(context, values);
}
ArrayRef<Attribute> ArrayAttr::getValue() const { return getImpl()->value; }

TypeAttr TypeAttr::get(Type type) { return Base::get(type.getContext(), type); }
Type TypeAttr::getValue() const { return getImpl()->value; }

SymbolRefAttr SymbolRefAttr::get(BIRContext *context, StringRef value,
                                 ArrayRef<FlatSymbolRefAttr> nestedRefs) {
  return Base::get(context, StringAttr::get(context, value), nestedRefs);
}
FlatSymbolRefAttr SymbolRefAttr::get(BIRContext *context, StringRef value) {
  return cast<FlatSymbolRefAttr>(get(context, value, {}));
}
StringAttr SymbolRefAttr::getRootReference() const { return getImpl()->root; }
StringAttr SymbolRefAttr::getLeafReference() const {
  auto refs = getNestedReferences();
  return refs.empty() ? getRootReference() : refs.back().getRootReference();
}
ArrayRef<FlatSymbolRefAttr> SymbolRefAttr::getNestedReferences() const {
  return getImpl()->nested;
}

DenseI32ArrayAttr DenseI32ArrayAttr::get(BIRContext *context,
                                         ArrayRef<int32_t> values) {
  return Base::get(context, values);
}

ArrayRef<int32_t> DenseI32ArrayAttr::asArrayRef() const {
  return getImpl()->value;
}

DenseI64ArrayAttr DenseI64ArrayAttr::get(BIRContext *context,
                                         ArrayRef<int64_t> values) {
  return Base::get(context, values);
}

ArrayRef<int64_t> DenseI64ArrayAttr::asArrayRef() const {
  return getImpl()->value;
}

FloatAttr FloatAttr::get(FloatType type, const APFloat &value) {
  assert(&value.getSemantics() == &type.getFloatSemantics() &&
         "mismatched float semantics");
  return Base::get(type.getContext(), type, value);
}

FloatAttr FloatAttr::get(FloatType type, double value) {
  APFloat number(value);
  bool losesInfo;
  number.convert(type.getFloatSemantics(), APFloat::rmNearestTiesToEven,
                 &losesInfo);
  return get(type, number);
}

FloatType FloatAttr::getType() const { return getImpl()->type; }
const APFloat &FloatAttr::getValue() const { return getImpl()->value; }

IntegerAttr IntegerAttr::get(Type type, const APInt &value) {
  assert(value.getBitWidth() == cast<IntegerType>(type).getWidth() &&
         "IntegerAttr::get: APInt bit width must match integer type width");
  return Base::get(type.getContext(), type, value);
}

IntegerAttr IntegerAttr::get(Type type, int64_t value) {
  APInt apValue(cast<IntegerType>(type).getWidth(), value,
                /*isSigned=*/false, /*implicitTrunc=*/true);
  return Base::get(type.getContext(), type, apValue);
}

IntegerType IntegerAttr::getType() const {
  return cast<IntegerType>(getImpl()->type);
}
const APInt &IntegerAttr::getValue() const { return getImpl()->value; }
int64_t IntegerAttr::getInt() const { return getValue().getSExtValue(); }

Type bir::getLiteralType(Attribute value) {
  if (auto integer = dyn_cast_if_present<IntegerAttr>(value))
    return integer.getType();
  if (auto fp = dyn_cast_if_present<FloatAttr>(value))
    return fp.getType();
  return {};
}

StringAttr StringAttr::get(BIRContext *context, const Twine &twine) {
  return get(twine, NoneType::get(context));
}

StringAttr StringAttr::get(const Twine &twine, Type type) {
  SmallVector<char, 32> tempStr;
  return Base::get(type.getContext(), twine.toStringRef(tempStr), type);
}

StringRef StringAttr::getValue() const { return getImpl()->value; }
Type StringAttr::getType() const { return getImpl()->type; }

NamedAttribute::NamedAttribute(StringAttr name, Attribute value)
    : name(name), value(value) {
  assert(name && value && "expected valid attribute name and value");
  assert(!name.empty() && "expected valid attribute name");
}

NamedAttribute::NamedAttribute(StringRef name, Attribute value) : value(value) {
  assert(value && "expected valid attribute value");
  assert(!name.empty() && "expected valid attribute name");
  this->name = StringAttr::get(value.getContext(), name);
}

StringAttr NamedAttribute::getName() const {
  return llvm::cast<StringAttr>(name);
}

void NamedAttribute::setName(StringAttr newName) {
  assert(newName && "expected valid attribute name");
  name = newName;
}

bool NamedAttribute::operator<(const NamedAttribute &rhs) const {
  return getName().getValue().compare(rhs.getName().getValue()) < 0;
}

bool NamedAttribute::operator<(StringRef rhs) const {
  return getName().getValue().compare(rhs) < 0;
}

//===----------------------------------------------------------------------===//
// DictionaryAttr
//===----------------------------------------------------------------------===//

/// Helper function that does either an in place sort or sorts from source array
/// into destination. If inPlace then storage is both the source and the
/// destination, else value is the source and storage destination. Returns
/// whether the order changed.
template <bool inPlace>
static bool dictionaryAttrSort(ArrayRef<NamedAttribute> value,
                               llvm::SmallVectorImpl<NamedAttribute> &storage) {
  // Specialize for the common case.
  switch (value.size()) {
  case 0:
    // Zero already sorted.
    if (!inPlace)
      storage.clear();
    break;
  case 1:
    // One already sorted but may need to be copied.
    if (!inPlace)
      storage.assign({value[0]});
    break;
  case 2: {
    bool isSorted = value[0] < value[1];
    if (inPlace) {
      if (!isSorted)
        std::swap(storage[0], storage[1]);
    } else if (isSorted) {
      storage.assign({value[0], value[1]});
    } else {
      storage.assign({value[1], value[0]});
    }
    return !isSorted;
  }
  default:
    if (!inPlace)
      storage.assign(value.begin(), value.end());
    // Check to see they are sorted already.
    bool isSorted = llvm::is_sorted(value);
    // If not, do a general sort.
    if (!isSorted)
      llvm::array_pod_sort(storage.begin(), storage.end());
    return !isSorted;
  }
  return false;
}

/// Returns an entry with a duplicate name from the given sorted array of named
/// attributes. Returns std::nullopt if all elements have unique names.
static std::optional<NamedAttribute>
findDuplicateElement(ArrayRef<NamedAttribute> value) {
  const std::optional<NamedAttribute> none{std::nullopt};
  if (value.size() < 2)
    return none;

  if (value.size() == 2)
    return value[0].getName() == value[1].getName() ? value[0] : none;

  const auto *it = std::adjacent_find(value.begin(), value.end(),
                                      [](NamedAttribute l, NamedAttribute r) {
                                        return l.getName() == r.getName();
                                      });
  return it != value.end() ? *it : none;
}

bool DictionaryAttr::sort(ArrayRef<NamedAttribute> value,
                          llvm::SmallVectorImpl<NamedAttribute> &storage) {
  bool isSorted = dictionaryAttrSort</*inPlace=*/false>(value, storage);
  assert(!findDuplicateElement(storage) &&
         "DictionaryAttr element names must be unique");
  return isSorted;
}

bool DictionaryAttr::sortInPlace(llvm::SmallVectorImpl<NamedAttribute> &array) {
  bool isSorted = dictionaryAttrSort</*inPlace=*/true>(array, array);
  assert(!findDuplicateElement(array) &&
         "DictionaryAttr element names must be unique");
  return isSorted;
}

std::optional<NamedAttribute>
DictionaryAttr::findDuplicate(llvm::SmallVectorImpl<NamedAttribute> &array,
                              bool isSorted) {
  if (!isSorted)
    dictionaryAttrSort</*inPlace=*/true>(array, array);
  return findDuplicateElement(array);
}

DictionaryAttr DictionaryAttr::get(BIRContext *context,
                                   ArrayRef<NamedAttribute> value) {
  if (value.empty())
    return Base::get(context, ArrayRef<NamedAttribute>());

  // We need to sort the element list to canonicalize it.
  SmallVector<NamedAttribute, 8> storage;
  if (dictionaryAttrSort</*inPlace=*/false>(value, storage))
    value = storage;
  assert(!findDuplicateElement(value) &&
         "DictionaryAttr element names must be unique");
  return Base::get(context, value);
}
/// Construct a dictionary with an array of values that is known to already be
/// sorted by name and uniqued.
DictionaryAttr DictionaryAttr::getWithSorted(BIRContext *context,
                                             ArrayRef<NamedAttribute> value) {
  if (value.empty())
    return Base::get(context, ArrayRef<NamedAttribute>());
  // Ensure that the attribute elements are unique and sorted.
  assert(llvm::is_sorted(
             value, [](NamedAttribute l, NamedAttribute r) { return l < r; }) &&
         "expected attribute values to be sorted");
  assert(!findDuplicateElement(value) &&
         "DictionaryAttr element names must be unique");
  return Base::get(context, value);
}

/// Return the specified attribute if present, null otherwise.
Attribute DictionaryAttr::get(StringRef name) const {
  auto it = impl::findAttrSorted(begin(), end(), name);
  return it.second ? it.first->getValue() : Attribute();
}
Attribute DictionaryAttr::get(StringAttr name) const {
  auto it = impl::findAttrSorted(begin(), end(), name);
  return it.second ? it.first->getValue() : Attribute();
}

/// Return the specified named attribute if present, std::nullopt otherwise.
std::optional<NamedAttribute> DictionaryAttr::getNamed(StringRef name) const {
  auto it = impl::findAttrSorted(begin(), end(), name);
  return it.second ? *it.first : std::optional<NamedAttribute>();
}
std::optional<NamedAttribute> DictionaryAttr::getNamed(StringAttr name) const {
  auto it = impl::findAttrSorted(begin(), end(), name);
  return it.second ? *it.first : std::optional<NamedAttribute>();
}

/// Return whether the specified attribute is present.
bool DictionaryAttr::contains(StringRef name) const {
  return impl::findAttrSorted(begin(), end(), name).second;
}
bool DictionaryAttr::contains(StringAttr name) const {
  return impl::findAttrSorted(begin(), end(), name).second;
}

DictionaryAttr::iterator DictionaryAttr::begin() const {
  return getValue().begin();
}
DictionaryAttr::iterator DictionaryAttr::end() const {
  return getValue().end();
}
size_t DictionaryAttr::size() const { return getValue().size(); }

ArrayRef<NamedAttribute> DictionaryAttr::getValue() const {
  return getImpl()->value;
}
