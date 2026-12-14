//===- AttrOrTypeFormatGen.h - BIR attribute and type format generator ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_TOOLS_BIRTBLGEN_ATTRORTYPEFORMATGEN_H_
#define BIR_TOOLS_BIRTBLGEN_ATTRORTYPEFORMATGEN_H_

#include "mlir/TableGen/Class.h"

namespace mlir::tblgen {
class AttrOrTypeDef;
} // namespace mlir::tblgen

namespace bir::tblgen {
/// Generate a parser and printer based on a custom assembly format for an
/// attribute or type.
void generateAttrOrTypeFormat(const mlir::tblgen::AttrOrTypeDef &def,
                              mlir::tblgen::MethodBody &parser,
                              mlir::tblgen::MethodBody &printer);
} // namespace bir::tblgen

#endif // BIR_TOOLS_BIRTBLGEN_ATTRORTYPEFORMATGEN_H_
