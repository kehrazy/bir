//===- DataFlowInterfaces.td - Data flow interfaces --------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_DATAFLOWINTERFACES_TD
#define BIR_INTERFACES_DATAFLOWINTERFACES_TD

include "bir/IR/Interface.td"

class DataFlowOpInterface<string name> : OpInterface<name> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/DataFlowInterfaces.h"];
}

def VectorConfigurationInterface
    : DataFlowOpInterface<"VectorConfigurationInterface"> {
  let description = [{
    An expression that selects a vector length and establishes the type of
    subsequent lane computations. Unknown dimensions and elements stay dynamic.
  }];
  let methods = [
    InterfaceMethod<"Return the configured vector type.", "::bir::Type", "getVtype">,
    InterfaceMethod<"Return the requested length, or null for maximum length.",
                    "::bir::Value", "getAvl">,
    InterfaceMethod<"Return the dynamic layout, or null for a static request.",
                    "::bir::Value", "getLayout">
  ];
}

def LoadOpInterface : DataFlowOpInterface<"LoadOpInterface"> {
  let description = [{
    A single result equal to the contents of the reported read location.
    The memory effects identify when the read takes place.
  }];
  let methods = [
    InterfaceMethod<"Return the location read.", "::bir::Value", "getSource">
  ];
}

def StoreOpInterface : DataFlowOpInterface<"StoreOpInterface"> {
  let description = [{
    A single assignment of the source value to the destination. The value
    is transferred unchanged, with no implicit conversion. A predicate or
    an implicit state dependency may preserve part of the destination.
  }];
  let methods = [
    InterfaceMethod<"Return the location written.",
                    "::bir::Value", "getDestination">,
    InterfaceMethod<"Return the value written.", "::bir::Value", "getSource">
  ];
}

def MemoryReferenceOpInterface : DataFlowOpInterface<"MemoryReferenceOpInterface"> {
  let description = [{
    A typed memory reference. Forming the reference need not access memory.
  }];
  let methods = [
    InterfaceMethod<"Return the byte address of the reference.",
                    "::bir::Value", "getAddress">
  ];
}

def OffsetOpInterface : DataFlowOpInterface<"OffsetOpInterface"> {
  let methods = [
    InterfaceMethod<[{
      Decompose an address into a base and a signed constant displacement.
      Return a null base if the decomposition cannot be established.
    }], "::bir::BaseAndOffset", "getBaseAndOffset">
  ];
}

def SignedOperandsOpInterface : DataFlowOpInterface<"SignedOperandsOpInterface"> {
  let methods = [
    InterfaceMethod<"Return the operands interpreted as signed integers.",
                    "::bir::OperandRange", "getSignedOperands", (ins), [{}],
                    [{ return $_insn.getInstruction()->getOperands(); }]>
  ];
}

def UnsignedOperandsOpInterface : DataFlowOpInterface<"UnsignedOperandsOpInterface"> {
  let methods = [
    InterfaceMethod<"Return the operands interpreted as unsigned integers.",
                    "::bir::OperandRange", "getUnsignedOperands", (ins), [{}],
                    [{ return $_insn.getInstruction()->getOperands(); }]>
  ];
}

#endif // BIR_INTERFACES_DATAFLOWINTERFACES_TD
