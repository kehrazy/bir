//===- CppGenUtilities.h - C++ emission helpers -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_TOOLS_BIRTBLGEN_CPPGENUTILITIES_H
#define BIR_TOOLS_BIRTBLGEN_CPPGENUTILITIES_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/raw_ostream.h"

namespace bir {
namespace tblgen {
/// Emit the summary and description as a C++ comment. If `terminateComment` is
/// true, terminates the comment with a `\n`.
void emitSummaryAndDescComments(llvm::raw_ostream &os, llvm::StringRef summary,
                                llvm::StringRef description,
                                bool terminateComment = true);

/// Emit an `#include` directive for every header in `headers`, sorted
/// and without duplicates. A header that could
/// break out of the directive is a fatal error.
void emitIncludes(llvm::raw_ostream &os,
                  llvm::ArrayRef<llvm::StringRef> headers);

/// Emit the description with the common indentation removed.
void emitDescription(llvm::StringRef description, llvm::raw_ostream &os,
                     llvm::StringRef prefix = {});
} // namespace tblgen
} // namespace bir

#endif // BIR_TOOLS_BIRTBLGEN_CPPGENUTILITIES_H
