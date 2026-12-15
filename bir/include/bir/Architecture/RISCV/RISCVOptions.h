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
namespace riscv {
struct Options : mlir::PassPipelineOptions<Options> {
  Option<std::string> isa{*this, "isa", llvm::cl::desc("RISC-V ISA string"),
                          llvm::cl::init("rv64i")};
};
} // namespace riscv

inline void registerRISCVArchitecture() {
  ArchitectureRegistration<riscv::Options>(
      "riscv", "RISC-V",
      [](DialectRegistry &registry, Location loc,
         const riscv::Options &options) -> LogicalResult {
        auto isa = riscv::ISA::parse(loc, options.isa);
        if (failed(isa))
          return failure();
        registry.addArchitecture<RISCV>(std::move(*isa));
        return success();
      });
}
} // namespace bir

#endif // BIR_ARCHITECTURE_RISCV_RISCVOPTIONS_H
