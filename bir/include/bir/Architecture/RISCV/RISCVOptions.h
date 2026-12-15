//===- RISCVOptions.h - RISC-V command-line options -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_RISCVOPTIONS_H
#define BIR_ARCHITECTURE_RISCV_RISCVOPTIONS_H

#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"

namespace bir {
#define GEN_ARCH_RISCV
#include "bir/Architecture/Architectures.h.inc"

inline LogicalResult RISCVOptions::addToRegistry(DialectRegistry &registry,
                                                 Location loc) const {
  auto parsed = riscv::ISA::parse(loc, isa, experimentalExtensions);
  if (failed(parsed))
    return failure();
  if (privilege == riscv::Privilege::VirtualSupervisor &&
      !parsed->hasExtension(riscv::Extension::H))
    return emitError(loc, "--riscv-privilege=vs requires the 'h' extension");
  registry.addArchitecture<RISCV>(std::move(*parsed), getFeatures(),
                                  privilege.getValue());
  return success();
}
} // namespace bir

#endif // BIR_ARCHITECTURE_RISCV_RISCVOPTIONS_H
