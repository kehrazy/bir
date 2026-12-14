//===- X86.h - X86 architecture ---------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86_H
#define BIR_ARCHITECTURE_X86_X86_H

#include "bir/Architecture/X86/IL/X86.h"
#include "bir/IR/Architecture.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

extern "C" {
#include "xed/xed-interface.h"
}

namespace bir {
namespace x86 {
enum class Mode {
  Real16,
  Real32,
  Legacy16,
  Legacy32,
  Compat16,
  Compat32,
  Long64
};
/// Extensions that change the meaning of existing instruction encodings.
struct Features {
  bool lzcnt = true;
  bool tzcnt = true;
};
} // namespace x86

class X86 final : public Architecture {
public:
  X86(BIRContext *context, x86::Mode mode, x86::Features features = {});

  static void profile(llvm::FoldingSetNodeID &id, x86::Mode mode,
                      x86::Features features = {}) {
    id.AddInteger(static_cast<unsigned>(mode));
    id.AddBoolean(features.lzcnt);
    id.AddBoolean(features.tzcnt);
  }
  x86::Mode getMode() const { return mode; }
  bool is64Bit() const { return mode == x86::Mode::Long64; }

  Value getStackPointer() const { return stackPointer; }
  Value getFramePointer() const { return framePointer; }

  /// Type of a linear address after applying the segment base.
  IntegerType getLinearAddressType() const { return linearAddressType; }

  struct DecodedInstruction {
    const X86 *target;
    ByteRangeLoc loc;
    StringAttr bytes;

    xed_iclass_enum_t getIClass() const {
      return xed_decoded_inst_get_iclass(&xed);
    }
    xed_iform_enum_t getIForm() const {
      return xed_decoded_inst_get_iform_enum(&xed);
    }
    StringRef getMnemonic() const;
    StringRef getIFormName() const;
    std::string getText() const;

    /// Return the target of a direct branch, if present.
    IntegerAttr getBranchTarget() const;

    /// Return the address saved by a near call, at its operand width.
    IntegerAttr getReturnAddress() const;

    /// Return the implicit change to SP in bytes for a near call or return.
    std::optional<int32_t> getStackAdjustment() const;
    ControlFlow getControlFlow() const;
    x86::FlagsAttr getFlags() const;

    /// Build the expression at this instruction's byte location.
    FailureOr<Instruction *> lift(OpBuilder &builder) const;

  private:
    friend class X86;
    DecodedInstruction(const X86 *target, ByteRangeLoc loc, StringAttr bytes,
                       const xed_decoded_inst_t &xed)
        : target(target), loc(loc), bytes(bytes), xed(xed) {}

    xed_decoded_inst_t xed;
  };

  /// Reaching flag writes for one straight-line instruction stream. A new
  /// stream starts with the architecture's incoming flags.
  class InstructionStream {
  public:
    explicit InstructionStream(const X86 &target) : target(target) {}
    FailureOr<Instruction *> lift(const DecodedInstruction &inst,
                                  OpBuilder &builder);
    FailureOr<Value> getCondition(OpBuilder &builder,
                                  FlagConditionAttrInterface predicate);

  private:
    const X86 &target;
    struct FlagState {
      // An absent writer denotes a live-in. A null writer kills the flag.
      std::optional<Instruction *> writer;
      SmallVector<Instruction *, 1> conditional;
    };
    llvm::SmallDenseMap<Attribute, FlagState, 8> writers;
    llvm::SmallDenseMap<Attribute, Value, 4> conditions;
  };

  /// Decode the first instruction and retain only the bytes it consumed.
  FailureOr<DecodedInstruction>
  decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view = {}) const;

#define X86_VALUE(name, reg, width) Value name;
#include "bir/Architecture/X86/X86Values.def"

  /// Segment bases contributing to linear addresses in this mode.
  Value csbase, dsbase, esbase, ssbase, fsbase, gsbase;

private:
  class Lifter;
  struct Operands;
  Value getSegmentBase(xed_reg_enum_t segment) const;
  Value getValue(xed_reg_enum_t reg) const;

  x86::Mode mode;
  x86::Features features;
  xed_state_t state;
  IntegerType linearAddressType;
  Value stackPointer, framePointer;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::X86)

#endif // BIR_ARCHITECTURE_X86_X86_H
