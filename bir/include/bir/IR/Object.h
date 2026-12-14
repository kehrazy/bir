//===- Object.h - Borrowed views of native objects --------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OBJECT_H
#define BIR_IR_OBJECT_H

#include "bir/Support/LLVM.h"
#include <cstddef>
#include <type_traits>

namespace bir {
class BIRContext;

namespace detail {
struct InterfaceConcept {
  virtual ~InterfaceConcept() = default;
};
} // namespace detail

/// A read-only view of a native object. Both the object and its context must
/// outlive the view.
class Object {
public:
  Object() = default;
  Object(std::nullptr_t) {}

  explicit operator bool() const { return value != nullptr; }
  bool operator==(Object other) const {
    return info == other.info && value == other.value;
  }
  bool operator!=(Object other) const { return !(*this == other); }

  TypeID getTypeID() const;

  template <typename Interface>
  typename Interface::Concept *getInterface() const {
    return static_cast<typename Interface::Concept *>(
        lookupInterface(Interface::getInterfaceID()));
  }

private:
  struct Class;
  Object(const Class *info, const void *value) : info(info), value(value) {}
  detail::InterfaceConcept *lookupInterface(TypeID interfaceID) const;

  const Class *info = nullptr;
  const void *value = nullptr;

  friend class BIRContext;
  template <typename, typename, typename>
  friend struct llvm::CastInfo;
};
} // namespace bir

namespace llvm {
template <typename To, typename From>
struct CastInfo<To, From,
                std::enable_if_t<std::is_base_of_v<bir::Object, From> &&
                                 !std::is_base_of_v<bir::Object, To>>> {
  static bool isPossible(bir::Object object) {
    return object.getTypeID() == bir::TypeID::get<To>();
  }
  static const To *doCast(bir::Object object) {
    return static_cast<const To *>(object.value);
  }
  static const To *castFailed() { return nullptr; }
  static const To *doCastIfPossible(bir::Object object) {
    return isPossible(object) ? doCast(object) : castFailed();
  }
};
} // namespace llvm

#endif // BIR_IR_OBJECT_H
