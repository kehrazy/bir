//===- PythonOptions.h - Python command-line options ------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_PYTHON_PYTHONOPTIONS_H
#define BIR_ARCHITECTURE_PYTHON_PYTHONOPTIONS_H

#include "bir/Architecture/Python/Python.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"

namespace bir {
#define GEN_ARCH_PYTHON
#include "bir/Architecture/Architectures.h.inc"
} // namespace bir

#endif // BIR_ARCHITECTURE_PYTHON_PYTHONOPTIONS_H
