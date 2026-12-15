//===- ArchitectureInterfaces.h - Architecture capabilities -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_ARCHITECTUREINTERFACES_H
#define BIR_INTERFACES_ARCHITECTUREINTERFACES_H

#include "bir/IR/Interface.h"
#include "bir/IR/Value.h"
#include "bir/Interfaces/SideEffectInterfaces.h"
#include <optional>

namespace bir {
class OpBuilder;

/// The lifted expression retains the instruction location. The optional
/// encoding form and mnemonic are valid for the duration of the callback.
using LiftCallback =
    llvm::function_ref<LogicalResult(Instruction *, StringRef, StringRef)>;

/// A member of a group of overlapping storage locations. An offset gives
/// the position of bit zero in the group's common bit numbering. Omit it
/// for aliases whose relation depends on additional machine state.
struct StorageAlias {
  StorageAlias(Value value, std::optional<unsigned> offset = std::nullopt,
               bool zeroExtend = false)
      : value(value), offset(offset), zeroExtend(zeroExtend) {}
  Value value;
  std::optional<unsigned> offset;
  /// Writing the member also clears the higher bits of wider aliases.
  bool zeroExtend;
};
} // namespace bir

#include "bir/Interfaces/ArchitectureInterfaces.h.inc"

#endif // BIR_INTERFACES_ARCHITECTUREINTERFACES_H
