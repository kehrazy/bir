//===- TestInterfaces.td - IR interface tests --------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/IR/Interface.td"

def CostInterface : ObjectInterface<"CostInterface"> {
  let cppNamespace = "::bir::test";
  let methods = [
    InterfaceMethod<"Return the latency in cycles.", "unsigned", "getLatency">,
    InterfaceMethod<"Estimate the cost of a sequence.", "unsigned", "getCost",
                    (ins "unsigned":$count)>
  ];
}

def TestBitWidthInterface : TypeInterface<"BitWidthInterface"> {
  let cppNamespace = "::bir::test";
  let methods = [
    InterfaceMethod<"Return the width of the encoded value.", "unsigned",
                    "getBitWidth">
  ];
}
