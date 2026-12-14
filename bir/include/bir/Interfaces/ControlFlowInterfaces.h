//===- ControlFlowInterfaces.h - Control flow interfaces --------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_CONTROLFLOWINTERFACES_H
#define BIR_INTERFACES_CONTROLFLOWINTERFACES_H

#include "bir/IR/OpDefinition.h"
#include <cstdint>
#include <optional>

namespace bir {
/// A transfer reported by a control flow model. Addresses refer to the same
/// byte view as the instruction.
class ControlFlow {
public:
  enum class Kind {
    FallThrough,
    Jump,
    ConditionalJump,
    Call,
    Return,
    Trap,
    Structured
  };

  /// Inspect the nested blocks when the exits cannot be expressed as a
  /// single transfer.
  static ControlFlow getStructured() { return ControlFlow(Kind::Structured); }
  static ControlFlow getFallThrough() { return ControlFlow(Kind::FallThrough); }
  static ControlFlow getJump(std::optional<uint64_t> target = std::nullopt) {
    return ControlFlow(Kind::Jump, target);
  }
  static ControlFlow getConditionalJump(std::optional<uint64_t> target) {
    return ControlFlow(Kind::ConditionalJump, target);
  }
  static ControlFlow getCall(std::optional<uint64_t> target) {
    return ControlFlow(Kind::Call, target);
  }
  static ControlFlow getReturn(std::optional<uint64_t> target = std::nullopt) {
    return ControlFlow(Kind::Return, target);
  }
  static ControlFlow getTrap() { return ControlFlow(Kind::Trap); }

  Kind getKind() const { return kind; }
  std::optional<uint64_t> getTarget() const { return target; }

private:
  explicit ControlFlow(Kind kind, std::optional<uint64_t> target = std::nullopt)
      : kind(kind), target(target) {}

  Kind kind;
  std::optional<uint64_t> target;
};
} // namespace bir

#include "bir/Interfaces/ControlFlowInterfaces.h.inc"

#endif // BIR_INTERFACES_CONTROLFLOWINTERFACES_H
