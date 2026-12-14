//===- Python.cpp - Python architecture -----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/Python/Python.h"
#include "bir/IR/DialectRegistry.h"
#include "bir/IR/OpImplementation.h"

#define GET_TYPEDEF_CLASSES
#include "bir/Architecture/Python/IL/PythonTypes.cpp.inc"

#define GET_OP_CLASSES
#include "bir/Architecture/Python/IL/PythonOps.cpp.inc"

using namespace bir;

MLIR_DEFINE_EXPLICIT_TYPE_ID(bir::Python)

Python::Python(BIRContext *context)
    : Architecture("python", context, TypeID::get<Python>()),
      objectType(python::ObjectType::get(context)) {}

Value Python::createLocal(StringRef name) { return addValue(name, objectType); }

void bir::registerPythonDialect(DialectRegistry &registry) {
  registry.addOperations<
#define GET_OP_LIST
#include "bir/Architecture/Python/IL/PythonOps.cpp.inc"
      >();
  registry.addTypes<
#define GET_TYPEDEF_LIST
#include "bir/Architecture/Python/IL/PythonTypes.cpp.inc"
      >();
}
