//===- FlagInterfaces.h - Deferred flag semantics ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_FLAGINTERFACES_H
#define BIR_INTERFACES_FLAGINTERFACES_H

#include "bir/IR/OpDefinition.h"

namespace bir {
class OpBuilder;
} // namespace bir

#include "bir/Interfaces/FlagInterfaces.h.inc"
#include "bir/Interfaces/FlagOpInterfaces.h.inc"

#endif // BIR_INTERFACES_FLAGINTERFACES_H
