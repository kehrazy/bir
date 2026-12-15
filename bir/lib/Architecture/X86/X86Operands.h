//===- X86Operands.h - Decoded X86 operands ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_X86_X86OPERANDS_H
#define BIR_LIB_ARCHITECTURE_X86_X86OPERANDS_H

#include "bir/Architecture/X86/X86.h"
#include "llvm/ADT/PointerUnion.h"
#include <optional>
#include <variant>

namespace bir {
struct X86::Operands {
  // Entries in both lists may point into this object.
  Operands() = default;
  Operands(const Operands &) = delete;
  Operands &operator=(const Operands &) = delete;

  /// Delay building the reference until all operands have been validated.
  struct MemoryOperand {
    Type elementType;
    IntegerType offsetType;
    /// VSIB addresses use a signed index per active data lane.
    VectorType indexType;
    Value segmentBase, base, index;
    unsigned scale;
    int64_t displacement;
    Value reference;
    bool masked = false;
    bool ripRelative = false;

    LogicalResult decode(const DecodedInstruction &inst, unsigned number,
                         bool addressOnly);
    Value getAddress(OpBuilder &b, IntegerType addressType,
                     Value extraOffset = {}) const;
  };

  using Storage = llvm::PointerUnion<Value, MemoryOperand *>;

  LogicalResult decode(const DecodedInstruction &inst);
  void setVectorMemoryType(Builder &b);

  std::optional<uint8_t> getControlByte() const {
    if (!inputs.empty())
      if (auto *imm = std::get_if<IntegerAttr>(&inputs.back()))
        return imm->getValue().getZExtValue();
    return std::nullopt;
  }

  SmallVector<std::variant<Storage, IntegerAttr>, 2> inputs;
  SmallVector<Storage, 1> outputs;
  MemoryOperand memory, secondMemory;
  Attribute ordering;
  FlagConditionAttrInterface sourceCondition;
  IntegerAttr defaultFlags;
  IntegerAttr roundingMode;
  IntegerType stackType;
  IntegerType maskType;
  VectorType vectorType;
  /// Encoded element formats of a floating-point conversion. The physical
  /// register width can exceed the number of bits the conversion uses.
  FloatType conversionSource, conversionResult;
  unsigned vectorLength = 0;
  Value counter;
  /// PadLock addresses its buffers through an implicit register bank
  /// selected by the effective address size.
  struct PadLockOperands {
    Value ax, bx, cx, dx, si, di;
  } padLock;
  /// Explicit selector and its cached linear base, when used in this mode.
  Value segment, segmentBase;
  Value mask;
  bool scalar = false;
  Value upperSource;
  bool maskAsControl = false;
  bool maskDestination = false;
  bool zeroing = false;
  bool broadcast = false;
  bool suppressExceptions = false;
  bool threeDNow = false;
  bool shortDescriptorBase = false;
  bool guestExit = false;
  bool x87 = false;
  unsigned x87Pops = 0;
};
} // namespace bir

#endif // BIR_LIB_ARCHITECTURE_X86_X86OPERANDS_H
