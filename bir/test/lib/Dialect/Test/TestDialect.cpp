//===- TestDialect.cpp - Test dialect -------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/DialectRegistry.h"

#define GET_TYPEDEF_CLASSES
#include "TestTypes.h.inc"
#define GET_ATTRDEF_CLASSES
#include "TestAttributes.h.inc"
#define GET_OP_CLASSES
#include "TestOps.h.inc"

#define GET_TYPEDEF_CLASSES
#include "TestTypes.cpp.inc"
#define GET_ATTRDEF_CLASSES
#include "TestAttributes.cpp.inc"
#define GET_OP_CLASSES
#include "TestOps.cpp.inc"

namespace test {
void registerTestDialect(bir::DialectRegistry &registry) {
  registry.addTypes<
#define GET_TYPEDEF_LIST
#include "TestTypes.cpp.inc"
      >();
  registry.addAttributes<
#define GET_ATTRDEF_LIST
#include "TestAttributes.cpp.inc"
      >();
  registry.addOperations<
#define GET_OP_LIST
#include "TestOps.cpp.inc"
      >();
}
} // namespace test
