//===- RISCV.h - RISCV architecture -----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_RISCV_H
#define BIR_ARCHITECTURE_RISCV_RISCV_H

#include "bir/Architecture/RISCV/ISA.h"
#include "bir/IR/Architecture.h"
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/Location.h"
#include "bir/Interfaces/ArchitectureInterfaces.h"

namespace bir {
namespace riscv {
enum class Opcode : uint16_t;
enum class Privilege { Unknown, User, Supervisor, VirtualSupervisor, Machine };

#define GEN_ARCH_RISCV_FEATURES
#include "bir/Architecture/Architectures.h.inc"
} // namespace riscv

class RISCV final : public Architecture {
public:
#define GEN_ARCH_RISCV_INTERFACES
#include "bir/Architecture/Architectures.h.inc"

  explicit RISCV(BIRContext *context, riscv::ISA isa = {},
                 riscv::Features features = {},
                 riscv::Privilege privilege = riscv::Privilege::Unknown);
  ~RISCV() override;
  static bool classof(const Architecture *arch) {
    return arch->getTypeID() == TypeID::get<RISCV>();
  }
  static void profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa = {},
                      riscv::Features features = {},
                      riscv::Privilege privilege = riscv::Privilege::Unknown);
  riscv::Privilege getPrivilege() const { return privilege; }
  const riscv::ISA &getISA() const { return isa; }

  /// Return zero for x0. RV32E and RV64E only expose x1 through x15.
  Value getX(unsigned index) const;
  /// The standard RISC-V calling convention uses x2 as the stack pointer.
  Value getStackPointer() const { return getX(2); }
  std::optional<unsigned> getIntegerArgumentSlot(Value input) const;
  /// Floating-point registers hold FLEN bits, including NaN-boxing bits.
  Value getF(unsigned index) const { return fpRegisters[index]; }
  /// Only an explicit machine configuration fixes the register width.
  unsigned getVLen() const { return vlen; }
  /// A vector register identifies a place. Each read supplies its lane type.
  Value getV(unsigned index) const { return vectorRegisters[index]; }
  /// Named control registers used by instruction semantics and Zicsr alike.
  Value getCSR(unsigned number) const;
  Value getReservation() const { return reservation; }
  Value getTiles() const { return tiles; }
  Value lookupInput(StringRef name) override;
  Value getInputView(Value input, Type type) const override;
  void getStateEffects(
      Instruction *op,
      llvm::SmallVectorImpl<MemoryEffects::EffectInstance> &effects) const;

  struct DecodedInstruction {
    const RISCV *arch;
    ByteRangeLoc loc;
    riscv::Opcode opcode;
    StringRef mnemonic;
    /// Compressed instructions use the operands of their base expansion.
    unsigned rd, rs1, rs2;
    int32_t immediate;

    using LiftFn = Instruction *(*)(const DecodedInstruction &, OpBuilder &,
                                    VectorType);
    LiftFn liftExtension = nullptr;
    uint32_t bits = 0;

    StringRef getMnemonic() const { return mnemonic; }
    FailureOr<Instruction *> lift(OpBuilder &builder) const;
  };

  LogicalResult lift(ArrayRef<uint8_t> bytes, uint64_t address,
                     OpBuilder &builder, LiftCallback emit) const;

  /// Decode one instruction, retaining the original length and mnemonic
  /// when expanding compressed instructions into base operations.
  FailureOr<DecodedInstruction>
  decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view = {}) const;

private:
  struct Decoder;
  riscv::ISA isa;
  riscv::Privilege privilege;
  unsigned vlen;
  std::unique_ptr<Decoder> decoder;
  SmallVector<Value, 31> registers;
  SmallVector<Value, 0> fpRegisters, vectorRegisters;
  mutable llvm::DenseMap<std::pair<Value, Type>, Value> inputViews;
  Value reservation, tiles;
  SmallVector<std::pair<unsigned, Value>, 0> csrs;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::RISCV)

#endif // BIR_ARCHITECTURE_RISCV_RISCV_H
