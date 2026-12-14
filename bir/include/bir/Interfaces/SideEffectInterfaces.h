//===- SideEffectInterfaces.h - Side effect interfaces ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_SIDEEFFECTINTERFACES_H
#define BIR_INTERFACES_SIDEEFFECTINTERFACES_H

#include "bir/IR/Attributes.h"
#include "bir/IR/OpDefinition.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/ErrorHandling.h"
#include <optional>

namespace bir {
namespace SideEffects {
//===----------------------------------------------------------------------===//
// Effects
//===----------------------------------------------------------------------===//

/// This class represents a base class for a specific effect type.
class Effect {
public:
  /// This base class is used for derived effects that are non-parametric.
  template <typename DerivedEffect, typename BaseEffect = Effect>
  class Base : public BaseEffect {
  public:
    using BaseT = Base<DerivedEffect>;

    /// Return the unique identifier for the base effects class.
    static TypeID getEffectID() { return TypeID::get<DerivedEffect>(); }

    /// 'classof' used to support llvm style cast functionality.
    static bool classof(const ::bir::SideEffects::Effect *effect) {
      return effect->getEffectID() == BaseT::getEffectID();
    }

    /// Returns a unique instance for the derived effect class.
    static DerivedEffect *get() {
      return BaseEffect::template get<DerivedEffect>();
    }
    using BaseEffect::get;

  protected:
    Base() : BaseEffect(BaseT::getEffectID()) {}
  };

  /// Return the unique identifier for the base effects class.
  TypeID getEffectID() const { return id; }

  /// Returns a unique instance for the given effect class.
  template <typename DerivedEffect>
  static DerivedEffect *get() {
    static_assert(std::is_base_of<Effect, DerivedEffect>::value,
                  "expected DerivedEffect to inherit from Effect");

    static DerivedEffect instance;
    return &instance;
  }

protected:
  Effect(TypeID id) : id(id) {}

private:
  /// The id of the derived effect class.
  TypeID id;
};

//===----------------------------------------------------------------------===//
// Resources
//===----------------------------------------------------------------------===//

/// This class represents a specific resource that an effect applies to. This
/// class represents an abstract interface for a given resource. Resources
/// form a hierarchy via getParent(); disjointness (isDisjointFrom) is used to
/// determine whether effects can conflict.
///
/// Scope: The resource hierarchy is for disjointness of *abstract* resources
/// (e.g. addressable memory vs. runtime state). It is deliberately *not*
/// intended for fine-grained regions with specific addresses/sizes, or for
/// alias classes / offset-based disambiguation; such concerns are out of scope
/// and should be handled by alias analysis or other mechanisms.
class Resource {
public:
  virtual ~Resource() = default;

  /// This base class is used for derived effects that are non-parametric.
  template <typename DerivedResource, typename BaseResource = Resource>
  class Base : public BaseResource {
  public:
    /// Use the current instantiation so get()/getResourceID() refer to this
    /// hierarchy's singleton, not Base<DerivedResource, Resource>'s.
    using BaseT = Base<DerivedResource, BaseResource>;

    /// Returns a unique instance for the given effect class.
    static DerivedResource *get() {
      static DerivedResource instance;
      return &instance;
    }

    /// Return the unique identifier for the base resource class.
    static TypeID getResourceID() { return TypeID::get<DerivedResource>(); }

    /// 'classof' used to support llvm style cast functionality. Returns true
    /// iff the resource is the same as or a descendant of this resource type
    /// in the hierarchy (so isa/cast work for ancestor checks).
    static bool classof(const Resource *resource) {
      return resource->isSubresourceOf(BaseT::get());
    }

  protected:
    Base() : BaseResource(BaseT::getResourceID()) {}
    /// Constructor for use when this type is used as a parent (BaseResource);
    /// allows the derived resource to pass its TypeID so the hierarchy is
    /// correct.
    Base(TypeID id) : BaseResource(id) {}
  };

  /// Return the unique identifier for the base resource class.
  TypeID getResourceID() const { return id; }

  /// Return a string name of the resource.
  virtual StringRef getName() const = 0;

  /// Return the parent resource in the hierarchy.
  virtual Resource *getParent() const;

  /// Returns true if this resource is addressable (effects on it can alias
  /// pointer-based memory). Default is true.
  virtual bool isAddressable() const { return true; }

  /// Returns true if this resource is a subresource of (or equal to) another.
  bool isSubresourceOf(const Resource *other) const {
    for (const Resource *r = this; r != nullptr; r = r->getParent()) {
#ifdef EXPENSIVE_CHECKS
      r->verifyImmediateParentAddressability();
#endif // EXPENSIVE_CHECKS
      if (r == other)
        return true;
    }
    return false;
  }

  /// Returns true if this resource is disjoint from another. Two resources are
  /// disjoint if neither is an ancestor of the other.
  bool isDisjointFrom(const Resource *other) const {
    return !isSubresourceOf(other) && !other->isSubresourceOf(this);
  }

protected:
  Resource(TypeID id) : id(id) {}

private:
#ifdef EXPENSIVE_CHECKS
  /// Verifies the single-link invariant: an addressable resource must not have
  /// a non-addressable parent. Used from isSubresourceOf() under
  /// EXPENSIVE_CHECKS so the invariant is checked when the hierarchy is
  /// traversed.
  void verifyImmediateParentAddressability() const {
    Resource *parent = getParent();
    if (parent && isAddressable() && !parent->isAddressable())
      llvm::report_fatal_error(
          llvm::Twine("Resource '") + getName() +
          "' is addressable but has non-addressable parent '" +
          parent->getName() + "'");
  }
#endif // EXPENSIVE_CHECKS

  /// The id of the derived resource class.
  TypeID id;
};

/// The default resource kind. It serves as the root of the resource hierarchy:
/// all resources that do not override getParent() have DefaultResource as their
/// parent.
struct DefaultResource : public Resource::Base<DefaultResource> {
  DefaultResource() = default;
  StringRef getName() const override { return "<Default>"; }
  Resource *getParent() const override { return nullptr; }

protected:
  /// For use when this type is the parent of another resource; allows the
  /// derived resource to pass its TypeID so the hierarchy is correct.
  DefaultResource(TypeID id) : Base(id) {}
};

/// All resources that do not override getParent() have DefaultResource
/// as their parent.
inline Resource *Resource::getParent() const { return DefaultResource::get(); }

/// An automatic allocation-scope resource that is valid in the context of a
/// parent AutomaticAllocationScope trait.
struct AutomaticAllocationScopeResource
    : public Resource::Base<AutomaticAllocationScopeResource, DefaultResource> {
  StringRef getName() const final { return "AutomaticAllocationScope"; }
  Resource *getParent() const override { return DefaultResource::get(); }
};

/// A single effect on a resource, optionally scoped to an operand or value.
template <typename EffectT>
class EffectInstance {
public:
  EffectInstance(EffectT *effect, Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), stage(0),
        effectOnFullRegion(false) {}
  EffectInstance(EffectT *effect, int stage, bool effectOnFullRegion,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), stage(stage),
        effectOnFullRegion(effectOnFullRegion) {}
  template <typename T,
            std::enable_if_t<llvm::is_one_of<T, OpOperand *, Value>::value,
                             bool> = true>
  EffectInstance(EffectT *effect, T value,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), value(value), stage(0),
        effectOnFullRegion(false) {
    checkResourceAllowsValue();
  }
  template <typename T,
            std::enable_if_t<llvm::is_one_of<T, OpOperand *, Value>::value,
                             bool> = true>
  EffectInstance(EffectT *effect, T value, int stage, bool effectOnFullRegion,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), value(value), stage(stage),
        effectOnFullRegion(effectOnFullRegion) {
    checkResourceAllowsValue();
  }
  EffectInstance(EffectT *effect, Attribute parameters,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), parameters(parameters), stage(0),
        effectOnFullRegion(false) {}
  EffectInstance(EffectT *effect, Attribute parameters, int stage,
                 bool effectOnFullRegion,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), parameters(parameters),
        stage(stage), effectOnFullRegion(effectOnFullRegion) {}
  template <typename T,
            std::enable_if_t<llvm::is_one_of<T, OpOperand *, Value>::value,
                             bool> = true>
  EffectInstance(EffectT *effect, T value, Attribute parameters,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), value(value),
        parameters(parameters), stage(0), effectOnFullRegion(false) {
    checkResourceAllowsValue();
  }
  template <typename T,
            std::enable_if_t<llvm::is_one_of<T, OpOperand *, Value>::value,
                             bool> = true>
  EffectInstance(EffectT *effect, T value, Attribute parameters, int stage,
                 bool effectOnFullRegion,
                 Resource *resource = DefaultResource::get())
      : effect(effect), resource(resource), value(value),
        parameters(parameters), stage(stage),
        effectOnFullRegion(effectOnFullRegion) {
    checkResourceAllowsValue();
  }

  /// Return the effect being applied.
  EffectT *getEffect() const { return effect; }

  /// Return the value the effect is applied on, or nullptr if there isn't a
  /// known value being affected.
  Value getValue() const {
    if (auto *operand = llvm::dyn_cast_if_present<OpOperand *>(value))
      return operand->get();
    return llvm::dyn_cast_if_present<Value>(value);
  }

  /// Returns the OpOperand effect is applied on, or nullptr if there isn't a
  /// known value being effected.
  template <typename T,
            std::enable_if_t<llvm::is_one_of<T, OpOperand *, Value>::value,
                             bool> = true>
  T getEffectValue() const {
    return llvm::dyn_cast_if_present<T>(value);
  }

  /// Return the resource that the effect applies to.
  Resource *getResource() const { return resource; }

  /// Return the parameters of the effect, if any.
  Attribute getParameters() const { return parameters; }

  /// Return the stage at which the effect occurs.
  int getStage() const { return stage; }

  /// Return whether the effect covers the full resource.
  bool getEffectOnFullRegion() const { return effectOnFullRegion; }

private:
  /// Effect on a non-addressable resource cannot have an associated Value.
  void checkResourceAllowsValue() {
    if (value && resource && !resource->isAddressable())
      llvm::report_fatal_error(
          llvm::Twine("EffectInstance: resource '") + resource->getName() +
          "' is non-addressable and cannot have an associated Value");
  }

  /// The specific effect being applied.
  EffectT *effect;

  /// The resource that the given value resides in.
  Resource *resource;

  llvm::PointerUnion<OpOperand *, Value> value;

  /// Additional parameters of the effect instance. An attribute is used for
  /// type-safe structured storage and context-based uniquing. Concrete effects
  /// can use this at their convenience. This is optionally null.
  Attribute parameters;

  /// Lower stages precede higher stages.
  int stage;

  bool effectOnFullRegion;
};
} // namespace SideEffects

//===----------------------------------------------------------------------===//
// Operation Memory-Effect Modeling
//===----------------------------------------------------------------------===//

namespace MemoryEffects {
/// This class represents the base class used for memory effects.
struct Effect : public SideEffects::Effect {
  using SideEffects::Effect::Effect;

  /// A base class for memory effects that provides helper utilities.
  template <typename DerivedEffect>
  using Base = SideEffects::Effect::Base<DerivedEffect, Effect>;

  static bool classof(const SideEffects::Effect *effect);
};
using EffectInstance = SideEffects::EffectInstance<Effect>;

/// The following effect indicates that the operation allocates from some
/// resource. An 'allocate' effect implies only allocation of the resource, and
/// not any visible mutation or dereference.
struct Allocate : public Effect::Base<Allocate> {};

/// The following effect indicates that the operation frees some resource that
/// has been allocated. An 'allocate' effect implies only de-allocation of the
/// resource, and not any visible allocation, mutation or dereference.
struct Free : public Effect::Base<Free> {};

/// The following effect indicates that the operation reads from some resource.
/// A 'read' effect implies only dereferencing of the resource, and not any
/// visible mutation.
struct Read : public Effect::Base<Read> {};

/// The following effect indicates that the operation writes to some resource. A
/// 'write' effect implies only mutating a resource, and not any visible
/// dereference or read.
struct Write : public Effect::Base<Write> {};
} // namespace MemoryEffects
} // namespace bir

#include "bir/Interfaces/SideEffectInterfaces.h.inc"

#endif // BIR_INTERFACES_SIDEEFFECTINTERFACES_H
