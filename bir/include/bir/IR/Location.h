//===- Location.h - Location attributes -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_LOCATION_H
#define BIR_IR_LOCATION_H

#include "bir/IR/Attributes.h"

namespace bir {
namespace AttributeTrait {
template <typename ConcreteType>
struct IsLocation {};
} // namespace AttributeTrait

class LocationAttr : public Attribute {
public:
  using Attribute::Attribute;

  static bool classof(Attribute attr) {
    return attr.hasTrait<AttributeTrait::IsLocation>();
  }
};

//===----------------------------------------------------------------------===//
// Location
//===----------------------------------------------------------------------===//

/// A non-nullable wrapper around a LocationAttr.
class Location {
public:
  Location(LocationAttr loc) : impl(loc) {
    assert(loc && "location should never be null.");
  }
  Location(const LocationAttr::ImplType *impl) : impl(impl) {
    assert(impl && "location should never be null.");
  }

  /// Return the context this location is uniqued in.
  BIRContext *getContext() const { return impl.getContext(); }

  /// Access the impl location attribute.
  operator LocationAttr() const { return impl; }
  LocationAttr *operator->() const { return const_cast<LocationAttr *>(&impl); }

  /// Comparison operators.
  bool operator==(Location rhs) const { return impl == rhs.impl; }
  bool operator!=(Location rhs) const { return !(*this == rhs); }

  /// Print the location.
  void print(raw_ostream &os) const { impl.print(os); }
  LLVM_DUMP_METHOD void dump() const { impl.dump(); }

  friend ::llvm::hash_code hash_value(Location arg);

  /// Methods for supporting PointerLikeTypeTraits.
  const void *getAsOpaquePointer() const { return impl.getAsOpaquePointer(); }
  static Location getFromOpaquePointer(const void *pointer) {
    return LocationAttr(reinterpret_cast<const AttributeStorage *>(pointer));
  }

  /// Support llvm style casting.
  static bool classof(Attribute attr) { return llvm::isa<LocationAttr>(attr); }

protected:
  /// The internal backing location attribute.
  LocationAttr impl;
};

class UnknownLoc
    : public Attribute::AttrBase<UnknownLoc, LocationAttr, AttributeStorage,
                                 AttributeTrait::IsLocation> {
public:
  using Base::Base;
};

namespace detail {
struct ByteRangeLocStorage;
} // namespace detail

/// A range of bytes in a view. The optional view attribute distinguishes
/// offsets in different inputs and in nested views of the same input.
class ByteRangeLoc : public Attribute::AttrBase<ByteRangeLoc, LocationAttr,
                                                detail::ByteRangeLocStorage,
                                                AttributeTrait::IsLocation> {
public:
  using Base::Base;
  static ByteRangeLoc get(BIRContext *context, uint64_t offset, uint64_t length,
                          Attribute view = {});
  uint64_t getOffset() const;
  uint64_t getLength() const;
  Attribute getView() const;
};

inline raw_ostream &operator<<(raw_ostream &os, const Location &loc) {
  loc.print(os);
  return os;
}

// Make Location hashable.
inline ::llvm::hash_code hash_value(Location arg) {
  return hash_value(arg.impl);
}
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::UnknownLoc)
MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::ByteRangeLoc)

namespace llvm {
// Type hash just like pointers.
template <>
struct DenseMapInfo<bir::Location> {
  static unsigned getHashValue(bir::Location val) {
    return bir::hash_value(val);
  }
  static bool isEqual(bir::Location LHS, bir::Location RHS) {
    return LHS == RHS;
  }
};

/// We align LocationStorage by 8, so allow LLVM to steal the low bits.
template <>
struct PointerLikeTypeTraits<bir::Location> {
public:
  static inline void *getAsVoidPointer(bir::Location I) {
    return const_cast<void *>(I.getAsOpaquePointer());
  }
  static inline bir::Location getFromVoidPointer(void *P) {
    return bir::Location::getFromOpaquePointer(P);
  }
  static constexpr int NumLowBitsAvailable =
      PointerLikeTypeTraits<bir::Attribute>::NumLowBitsAvailable;
};

/// The constructors in bir::Location ensure that the class is a non-nullable
/// wrapper around bir::LocationAttr. Override default behavior and always
/// return true for isPresent().
template <>
struct ValueIsPresent<bir::Location> {
  using UnwrappedType = bir::Location;
  static inline bool isPresent(const bir::Location &location) { return true; }
};

/// Add support for llvm style casts. We provide a cast between To and From if
/// From is bir::Location or derives from it.
template <typename To, typename From>
struct CastInfo<
    To, From,
    std::enable_if_t<std::is_same_v<bir::Location, std::remove_const_t<From>> ||
                     std::is_base_of_v<bir::Location, From>>>
    : DefaultDoCastIfPossible<To, From, CastInfo<To, From>> {

  static inline bool isPossible(bir::Location location) {
    /// Return a constant true instead of a dynamic true when casting to self or
    /// up the hierarchy. Additionally, all casting info is deferred to the
    /// wrapped bir::LocationAttr instance stored in bir::Location.
    return std::is_same_v<To, std::remove_const_t<From>> ||
           isa<To>(static_cast<bir::LocationAttr>(location));
  }

  static inline To castFailed() { return To(); }

  static inline To doCast(bir::Location location) {
    return To(location->getImpl());
  }
};
} // namespace llvm

#endif // BIR_IR_LOCATION_H
