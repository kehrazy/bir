//===- ControlFlowInterfaces.td - Control flow interfaces --*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_CONTROLFLOWINTERFACES_TD
#define BIR_INTERFACES_CONTROLFLOWINTERFACES_TD

include "bir/IR/Interface.td"

def ControlFlowInterface : OpInterface<"ControlFlowInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/ControlFlowInterfaces.h"];
  let description = [{
    Describes the effect of an instruction or expression on control flow.
  }];
  let methods = [
    InterfaceMethod<[{
      Return the transfer at the end of the instruction.
    }], "::bir::ControlFlow", "getControlFlow">
  ];
}

def RegionBranchOpInterface : OpInterface<"RegionBranchOpInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/ControlFlowInterfaces.h"];
  let description = [{
    Describe transitions among the single-block regions of an operation.
    A null predecessor means entry from the parent. A null successor
    continues in the parent after the operation.
  }];
  let methods = [
    InterfaceMethod<"Append possible successors after normal completion.",
      "void", "getSuccessorRegions",
      (ins "::bir::Region *":$from,
           "::llvm::SmallVectorImpl<::bir::Region *> &":$successors)>
  ];
}

#endif // BIR_INTERFACES_CONTROLFLOWINTERFACES_TD
