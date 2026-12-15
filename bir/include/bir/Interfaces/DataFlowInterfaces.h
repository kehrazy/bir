//===- DataFlowInterfaces.h - Data flow interfaces --------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_DATAFLOWINTERFACES_H
#define BIR_INTERFACES_DATAFLOWINTERFACES_H

#include "bir/IR/OpDefinition.h"

namespace bir {
struct BaseAndOffset {
  Value base;
  int64_t offset = 0;
};
} // namespace bir

#include "bir/Interfaces/DataFlowInterfaces.h.inc"

#endif // BIR_INTERFACES_DATAFLOWINTERFACES_H
