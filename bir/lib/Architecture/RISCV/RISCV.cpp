//===- RISCV.cpp - RISCV architecture -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/IR/BuiltinOps.h"
#include "llvm/TargetParser/RISCVISAInfo.h"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::RISCV)

FailureOr<riscv::ISA> riscv::ISA::parse(Location loc, StringRef march,
                                        bool enableExperimentalExtensions) {
  auto info =
      llvm::RISCVISAInfo::parseArchString(march, enableExperimentalExtensions);
  if (!info) {
    std::string message = llvm::toString(info.takeError());
    // LLVM names the compiler option in the diagnostic.
    StringRef flag = "-menable-experimental-extensions";
    if (size_t pos = message.find(flag); pos != std::string::npos)
      message.replace(pos, flag.size(), "--riscv-experimental-extensions");
    return emitError(loc) << "invalid RISC-V ISA '" << march
                          << "': " << message;
  }
  ISA isa;
  isa.xlen = (*info)->getXLen();
  isa.extensions = (*info)->getExtensions();
  return isa;
}

void RISCV::profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa,
                    riscv::Features features) {
  features.profile(id);
  id.AddInteger(isa.getXLen());
  for (const auto &[name, version] : isa.getExtensions()) {
    id.AddString(name);
    id.AddInteger(version.Major);
    id.AddInteger(version.Minor);
  }
}

static constexpr llvm::StringLiteral abiNames[] = {
    "zero", "ra", "sp", "gp", "tp",  "t0",  "t1", "t2", "s0", "s1", "a0",
    "a1",   "a2", "a3", "a4", "a5",  "a6",  "a7", "s2", "s3", "s4", "s5",
    "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};

RISCV::RISCV(BIRContext *context, riscv::ISA isa, riscv::Features features)
    : Architecture("riscv", context, TypeID::get<RISCV>()), isa(std::move(isa)),
      registers(this->isa.getNumRegisters() - 1) {
  IntegerType type = IntegerType::get(context, this->isa.getXLen());
  for (auto [index, reg] : llvm::enumerate(registers))
    reg = features.abiNames ? addValue(abiNames[index + 1], type)
                            : addValue(("x" + Twine(index + 1)).str(), type);
}

Value RISCV::getX(unsigned index) const {
  assert(index <= registers.size() && "invalid integer register");
  if (index)
    return registers[index - 1];

  OpBuilder builder(getContext());
  return builder.constant(builder.getIntegerType(isa.getXLen()), 0);
}

Value RISCV::lookupInput(StringRef name) {
  unsigned index;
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
