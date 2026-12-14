//===- OpFormatGen.h - BIR operation format generator -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the interface for generating parsers and printers from the
// declarative format.
//
//===----------------------------------------------------------------------===//

#ifndef BIR_TOOLS_BIRTBLGEN_OPFORMATGEN_H_
#define BIR_TOOLS_BIRTBLGEN_OPFORMATGEN_H_

namespace mlir::tblgen {
class Class;
class Operator;
} // namespace mlir::tblgen

namespace bir::tblgen {
/// Return whether the operation has native properties, including segment sizes.
bool hasProperties(const mlir::tblgen::Operator &op);

/// Generate the assembly format for the given operator.
void generateOpFormat(const mlir::tblgen::Operator &op,
                      mlir::tblgen::Class &opClass);
} // namespace bir::tblgen

#endif // BIR_TOOLS_BIRTBLGEN_OPFORMATGEN_H_
