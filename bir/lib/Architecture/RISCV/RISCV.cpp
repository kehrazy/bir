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

FailureOr<riscv::ISA> riscv::ISA::parse(Location loc, StringRef march) {
  auto info = llvm::RISCVISAInfo::parseArchString(
      march, /*EnableExperimentalExtension=*/false);
  if (!info)
    return emitError(loc) << "invalid RISC-V ISA '" << march
                          << "': " << llvm::toString(info.takeError());
  ISA isa;
  isa.xlen = (*info)->getXLen();
  isa.extensions = (*info)->getExtensions();
  return isa;
}

void RISCV::profile(llvm::FoldingSetNodeID &id, const riscv::ISA &isa) {
  id.AddInteger(isa.getXLen());
  for (const auto &[name, version] : isa.getExtensions()) {
    id.AddString(name);
    id.AddInteger(version.Major);
    id.AddInteger(version.Minor);
  }
}

RISCV::RISCV(BIRContext *context, riscv::ISA isa)
    : Architecture("riscv", context, TypeID::get<RISCV>()), isa(std::move(isa)),
      registers(this->isa.getNumRegisters() - 1) {
  IntegerType type = IntegerType::get(context, this->isa.getXLen());
  for (auto [index, reg] : llvm::enumerate(registers))
    reg = addValue(("x" + Twine(index + 1)).str(), type);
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
  if (!name.consume_front("x") || name.getAsInteger(10, index) ||
      index > registers.size())
    return {};
  return getX(index);
}
