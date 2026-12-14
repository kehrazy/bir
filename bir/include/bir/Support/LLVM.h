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
#include "llvm/Support/LogicalResult.h"

namespace llvm {
class APFloat;
class APInt;
struct fltSemantics;
class Twine;
class raw_ostream;
} // namespace llvm

namespace bir {
using llvm::APFloat;
using llvm::APInt;
using llvm::ArrayRef;
using llvm::cast;
using llvm::dyn_cast;
using llvm::dyn_cast_if_present;
using llvm::failed;
using llvm::failure;
using llvm::FailureOr;
using llvm::isa;
using llvm::LogicalResult;
using llvm::MutableArrayRef;
using llvm::ParseResult;
using llvm::raw_ostream;
using llvm::SmallVector;
using llvm::StringRef;
using llvm::succeeded;
using llvm::success;
using llvm::Twine;
using mlir::TypeID;
} // namespace bir

#endif // BIR_SUPPORT_LLVM_H
