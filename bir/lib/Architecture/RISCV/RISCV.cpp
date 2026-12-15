//===- RISCV.cpp - RISCV architecture -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCV.h"
#include "RISCVDecoder.h"
#include "bir/IR/BuiltinOps.h"
#include "llvm/Support/Endian.h"
#include <array>

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::RISCV)

void RISCV::profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa,
                    riscv::Features features, riscv::Privilege privilege) {
  features.profile(id);
  id.AddInteger(static_cast<unsigned>(privilege));
  id.AddInteger(isa.getXLen());
  for (riscv::Extension ext : isa.getExtensions())
    id.AddInteger(static_cast<unsigned>(ext));
}

/// Index ordinary instructions by major opcode, and compressed instructions
/// by quadrant and funct3. The generated order resolves overlapping masks.
struct RISCV::Decoder {
  struct Pattern {
    riscv::Opcode opcode;
    StringRef mnemonic;
    uint32_t mask, match;
    DecodedInstruction::LiftFn lift;
  };
  std::array<SmallVector<Pattern, 0>, 32 + 3 * 8> groups;
  const bool embedded;
  bool available = false;

  static unsigned getGroup(uint32_t bits) {
    unsigned quadrant = bits & 3;
    if (quadrant == 3)
      return (bits >> 2) & 31;
    return 32 + 8 * quadrant + ((bits >> 13) & 7);
  }

  bool validOperands(riscv::Opcode opcode, uint32_t bits) const {
    using riscv::Opcode;
    [[maybe_unused]] unsigned list = (bits >> 4) & 15;
    [[maybe_unused]] unsigned firstReg = (bits >> 7) & 31;
    [[maybe_unused]] unsigned first = firstReg & 7, second = (bits >> 2) & 7;
    switch (opcode) {
#define GET_RISCV_CHECKS
#include "bir/Architecture/RISCV/RISCVDecoder.inc"
    default:
      return true;
    }
  }

  explicit Decoder(const riscv::ISA &isa)
      : embedded(isa.hasExtension(riscv::Extension::E)) {
    using riscv::Extension;
    using riscv::Opcode;
    auto add = [&](Opcode opcode, StringRef mnemonic, uint32_t mask,
                   uint32_t match, uint32_t registerMask,
                   DecodedInstruction::LiftFn lift = nullptr) {
      if (embedded)
        mask |= registerMask;
      groups[getGroup(match)].push_back({opcode, mnemonic, mask, match, lift});
    };
#define GET_RISCV_DECODER
#include "bir/Architecture/RISCV/RISCVDecoder.inc"
    // Extension encodings may refine a base instruction (e.g. PAUSE
    // within FENCE). Prefer the most specific enabled match.
    for (auto &group : groups)
      llvm::stable_sort(group, [](const Pattern &a, const Pattern &b) {
        return llvm::popcount(a.mask) > llvm::popcount(b.mask);
      });
  }
};

RISCV::~RISCV() = default;

FailureOr<RISCV::DecodedInstruction>
RISCV::decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view) const {
  auto location = [&](size_t length) {
    return ByteRangeLoc::get(getContext(), address, length, view);
  };
  if (!decoder->available)
    return emitError(location(0),
                     "RISC-V base ISA was not enabled at build time");
  // The first parcel determines the size. Instruction parcels are always
  // little-endian, independently of the data memory byte order.
  if (bytes.size() < 2)
    return emitError(location(bytes.size()),
                     "incomplete RISC-V instruction parcel");
  uint32_t bits = llvm::support::endian::read16le(bytes.data());
  unsigned size = 2;
  if ((bits & 3) == 3) {
    if ((bits & 31) == 31)
      return emitError(location(2), "unsupported RISC-V instruction length");
    if (bytes.size() < 4)
      return emitError(location(bytes.size()),
                       "incomplete 32-bit RISC-V instruction");
    bits = llvm::support::endian::read32le(bytes.data());
    size = 4;
  }
  ByteRangeLoc loc = location(size);
  for (const auto &pattern : decoder->groups[Decoder::getGroup(bits)]) {
    if ((bits & pattern.mask) != pattern.match)
      continue;
    if (!decoder->validOperands(pattern.opcode, bits))
      continue;
    if (pattern.lift)
      return DecodedInstruction{this,
                                loc,
                                pattern.opcode,
                                pattern.mnemonic,
                                (bits >> 7) & 31,
                                (bits >> 15) & 31,
                                (bits >> 20) & 31,
                                0,
                                pattern.lift,
                                bits};
    return riscv::decodeOperands(*this, loc, pattern.opcode, pattern.mnemonic,
                                 bits);
  }
  return emitError(loc, "invalid instruction for the selected RISC-V ISA");
}

static constexpr llvm::StringLiteral abiNames[] = {
    "zero", "ra", "sp", "gp", "tp",  "t0",  "t1", "t2", "s0", "s1", "a0",
    "a1",   "a2", "a3", "a4", "a5",  "a6",  "a7", "s2", "s3", "s4", "s5",
    "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};

RISCV::RISCV(BIRContext *context, riscv::ISA isa, riscv::Features features,
             riscv::Privilege privilege)
    : Architecture("riscv", context, TypeID::get<RISCV>()), isa(std::move(isa)),
      privilege(privilege), vlen(features.vlen),
      decoder(std::make_unique<Decoder>(this->isa)),
      registers(this->isa.getNumRegisters() - 1) {
  IntegerType type = IntegerType::get(context, this->isa.getXLen());
  for (auto [index, reg] : llvm::enumerate(registers))
    reg = features.abiNames ? addValue(abiNames[index + 1], type)
                            : addValue(("x" + Twine(index + 1)).str(), type);

  if (this->isa.hasExtension(riscv::Extension::Zalrsc))
    reservation = addValue("reservation", RefType::get(type));

  auto addCSR = [&](unsigned number, StringRef name) {
    csrs.emplace_back(number, addValue(name, RefType::get(type)));
  };
  using riscv::Extension;
  addCSR(0x300, "mstatus");
  addCSR(0x341, "mepc");
  if (this->isa.hasExtension(Extension::S)) {
    addCSR(0x100, "sstatus");
    addCSR(0x141, "sepc");
  }
  if (this->isa.hasExtension(Extension::Sdext)) {
    addCSR(0x7b0, "dcsr");
    addCSR(0x7b1, "dpc");
  }
  if (this->isa.hasExtension(Extension::Smrnmi)) {
    addCSR(0x741, "mnepc");
    addCSR(0x744, "mnstatus");
  }
  if (this->isa.hasExtension(Extension::Zicfiss))
    addCSR(0x011, "ssp");
  if (this->isa.hasExtension(Extension::Zcmt))
    addCSR(0x017, "jvt");
  if (this->isa.getFLen() || this->isa.hasExtension(riscv::Extension::Zfinx)) {
    addCSR(0x001, "fflags");
    addCSR(0x002, "frm");
  }

  if (unsigned flen = this->isa.getFLen())
    for (unsigned index = 0; index != 32; ++index)
      fpRegisters.push_back(addValue(("f" + Twine(index)).str(),
                                     IntegerType::get(context, flen)));

  if (this->isa.hasExtension(Extension::P) ||
      this->isa.hasExtension(Extension::Zve32x))
    addCSR(0x009, "vxsat");
  if (this->isa.hasExtension(Extension::Zvtbase)) {
    addCSR(0xc23, "mtype");
    auto tileStorage =
        VectorType::get({VectorType::kDynamic, VectorType::kDynamic},
                        IntegerType::get(context, 8));
    tiles = addValue("tiles", RefType::get(tileStorage));
  }

  if (unsigned minimum = this->isa.getMinVLen()) {
    addCSR(0x008, "vstart");

    addCSR(0x00a, "vxrm");
    addCSR(0xc20, "vl");
    addCSR(0xc21, "vtype");
    addCSR(0xc22, "vlenb");
    assert((!vlen ||
            (llvm::isPowerOf2_32(vlen) && vlen >= minimum && vlen <= 65536)) &&
           "invalid vector register width");
    auto storage =
        VectorType::get({VectorType::kDynamic}, NoneType::get(context));
    for (unsigned index = 0; index != 32; ++index)
      vectorRegisters.push_back(addValue(("v" + Twine(index)).str(), storage));
  }
}

Value RISCV::getX(unsigned index) const {
  assert(index <= registers.size() && "invalid integer register");
  if (index)
    return registers[index - 1];

  OpBuilder builder(getContext());
  return builder.constant(builder.getIntegerType(isa.getXLen()), 0);
}

std::optional<unsigned> RISCV::getIntegerArgumentSlot(Value input) const {
  // The standard integer convention uses a0-a7, or a0-a5 for the E ABI.
  unsigned count = isa.getNumRegisters() == 16 ? 6 : 8;
  for (unsigned index = 0; index < count; ++index)
    if (getX(10 + index) == input)
      return index;
  return std::nullopt;
}

Value RISCV::getCSR(unsigned number) const {
  for (auto [id, value] : csrs)
    if (number == id)
      return value;
  return {};
}

Value RISCV::lookupInput(StringRef name) {
  if (name == "tiles")
    return tiles;
  if (name == "reservation")
    return reservation;
  for (auto [id, value] : csrs)
    if (name == value.getName())
      return value;
  unsigned index;
  if (name.starts_with("v") || (name.starts_with("f") && name != "fp")) {
    const auto &file = name.front() == 'v' ? vectorRegisters : fpRegisters;
    if (name.drop_front().getAsInteger(10, index) || index >= file.size())
      return {};
    return file[index];
  }
  if (name.consume_front("x")) {
    if (name.getAsInteger(10, index))
      return {};
  } else {
    // The frame pointer, when present, aliases s0.
    auto it = llvm::find(abiNames, name == "fp" ? StringRef("s0") : name);
    index = it - std::begin(abiNames);
  }
  return index < isa.getNumRegisters() ? getX(index) : Value();
}
