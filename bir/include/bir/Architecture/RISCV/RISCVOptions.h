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
#include "llvm/Support/MathExtras.h"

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
  if (vlen.getNumOccurrences()) {
    unsigned minimum = parsed->getMinVLen();
    if (!minimum)
      return emitError(loc, "--riscv-vlen requires a vector extension");
    if (!llvm::isPowerOf2_32(vlen) || vlen < minimum || vlen > 65536)
      return emitError(loc) << "--riscv-vlen must be a power of two between "
                            << minimum << " and 65536";
  }
  registry.addArchitecture<RISCV>(std::move(*parsed), getFeatures(),
                                  privilege.getValue());
  return success();
}
} // namespace bir

#endif // BIR_ARCHITECTURE_RISCV_RISCVOPTIONS_H
