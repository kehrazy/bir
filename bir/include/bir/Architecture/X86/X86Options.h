//===- X86Options.h - X86 command-line options ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86OPTIONS_H
#define BIR_ARCHITECTURE_X86_X86OPTIONS_H

#include "bir/Architecture/X86/X86Architecture.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/MathExtras.h"

namespace bir {
#define GEN_ARCH_X86
#include "bir/Architecture/Architectures.h.inc"

inline LogicalResult X86Options::addToRegistry(DialectRegistry &registry,
                                               Location loc) const {
  if (!mode.hasValue())
    return emitError(loc, "--arch=x86 requires --x86-mode");
  if (mode.getNumOccurrences() > 1)
    return emitError(loc, "X86 machine mode specified twice");
  if (!llvm::isPowerOf2_32(cacheLineBytes) || cacheLineBytes < 8 ||
      cacheLineBytes > 1024)
    return emitError(
        loc,
        "--x86-cache-line-bytes must be a power of two between 8 and 1024");
  if (mawau > 16)
    return emitError(loc, "--x86-mawau cannot add more than 16 address bits");
  if (physicalAddressBits < 12 || physicalAddressBits > 64)
    return emitError(loc,
                     "--x86-physical-address-bits must be between 12 and 64");
  if (keyRestrictions & ~7u)
    return emitError(loc,
                     "--x86-key-restrictions only accepts bits 0 through 2");
  if (wrappingKeyControls & ~3u)
    return emitError(loc,
                     "--x86-wrapping-key-controls only accepts bits 0 and 1");
  if (abi != x86::ABI::Unknown && mode != x86::Mode::Long64)
    return emitError(loc, "--x86-abi requires --x86-mode=long64");
  registry.addArchitecture<X86>(mode.getValue(), getFeatures(), abi.getValue());
  return success();
}
} // namespace bir

#endif // BIR_ARCHITECTURE_X86_X86OPTIONS_H
