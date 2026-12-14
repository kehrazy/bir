//===- Interface.td - Interfaces for native objects --------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_INTERFACE_TD
#define BIR_IR_INTERFACE_TD

include "mlir/IR/Interfaces.td"

class ObjectInterface<string name> : Interface<name> {
  let cppNamespace = "::bir";
}

#endif // BIR_IR_INTERFACE_TD
