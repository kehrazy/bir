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
#include "bir/IR/Location.h"

namespace bir {
namespace riscv {
enum class Opcode : uint16_t;

#define GEN_ARCH_RISCV_FEATURES
#include "bir/Architecture/Architectures.h.inc"
} // namespace riscv

class RISCV final : public Architecture {
public:
  explicit RISCV(BIRContext *context, riscv::ISA isa = {},
                 riscv::Features features = {});
  ~RISCV() override;
  static bool classof(const Architecture *arch) {
    return arch->getTypeID() == TypeID::get<RISCV>();
  }
  static void profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa = {},
                      riscv::Features features = {});
  const riscv::ISA &getISA() const { return isa; }

  /// Return zero for x0. RV32E and RV64E only expose x1 through x15.
  Value getX(unsigned index) const;
  Value lookupInput(StringRef name) override;

  struct DecodedInstruction {
    const RISCV *arch;
    ByteRangeLoc loc;
    riscv::Opcode opcode;
    StringRef mnemonic;
    /// Compressed instructions use the operands of their base expansion.
    unsigned rd, rs1, rs2;
    int32_t immediate;

    StringRef getMnemonic() const { return mnemonic; }
    FailureOr<Instruction *> lift(OpBuilder &builder) const;
  };

  /// Decode one instruction at the given address. The result owns the
  /// instruction bits, including the original width for compressed branches.
  FailureOr<DecodedInstruction>
  decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view = {}) const;

private:
  struct Decoder;
  riscv::ISA isa;
  std::unique_ptr<Decoder> decoder;
  SmallVector<Value, 31> registers;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::RISCV)

#endif // BIR_ARCHITECTURE_RISCV_RISCV_H
