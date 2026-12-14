//===- Interface.h - Interfaces for native objects --------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INTERFACE_H
#define BIR_IR_INTERFACE_H

#include "bir/IR/Object.h"
#include "mlir/Support/InterfaceSupport.h"
#include <utility>

namespace bir {
namespace detail {
template <typename ConcreteType, template <typename> class Trait>
struct ObjectTrait {};

template <typename T>
const T &getModelValue(const Object &object) {
  if constexpr (std::is_same_v<T, Object>)
    return object;
  else
    return *cast<T>(object);
}
} // namespace detail

/// A typed view of an object and the model selected by its context.
template <typename ConcreteType, typename Traits>
class ObjectInterface
    : public mlir::detail::Interface<ConcreteType, Object, Traits, Object,
                                     detail::ObjectTrait> {
public:
  using Base = mlir::detail::Interface<ConcreteType, Object, Traits, Object,
                                       detail::ObjectTrait>;
  using Base::Base;

  static typename Traits::Concept *getInterfaceFor(Object object) {
    return object.getInterface<ConcreteType>();
  }
};
} // namespace bir

namespace llvm {
template <typename To, typename From>
struct CastInfo<To, From,
                std::enable_if_t<std::is_base_of_v<bir::Object, From> &&
                                 std::is_base_of_v<bir::Object, To>>>
    : NullableValueCastFailed<To> {
  static bool isPossible(bir::Object object) { return To::classof(object); }
  static To doCast(bir::Object object) { return To(object); }
  static To doCastIfPossible(bir::Object object) {
    if (const auto *impl = To::getInterfaceFor(object))
      return To(object, impl);
    return nullptr;
  }
};
} // namespace llvm

#endif // BIR_IR_INTERFACE_H
