//===- InitAllArchitectures.h - Architecture registration -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INITALLARCHITECTURES_H
#define BIR_INITALLARCHITECTURES_H

#include "bir/Architecture/Python/PythonOptions.h"
#include "bir/Architecture/RISCV/RISCVOptions.h"
#include "bir/Architecture/X86/X86Options.h"

namespace bir {
/// Register the architecture selectors and their command-line options.
inline void registerAllArchitectures(ArchitectureRegistry &registry) {
  registerPythonArchitecture(registry);
  registerRISCVArchitecture(registry);
  registerX86Architecture(registry);
}
} // namespace bir

#endif // BIR_INITALLARCHITECTURES_H
