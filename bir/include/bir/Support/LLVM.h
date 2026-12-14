//===- LLVM.h - Import common LLVM types ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_SUPPORT_LLVM_H
#define BIR_SUPPORT_LLVM_H

#include "mlir/Support/TypeID.h"
#include "llvm/Support/Casting.h"

namespace bir {
using llvm::ArrayRef;
using llvm::cast;
using llvm::dyn_cast;
using llvm::dyn_cast_if_present;
using llvm::isa;
using llvm::MutableArrayRef;
using llvm::SmallVector;
using llvm::StringRef;
using mlir::TypeID;
} // namespace bir

#endif // BIR_SUPPORT_LLVM_H
