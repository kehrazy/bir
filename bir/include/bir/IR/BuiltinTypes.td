//===- BuiltinTypes.td - Built-in expression types ---------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILTINTYPES_TD
#define BIR_IR_BUILTINTYPES_TD

include "bir/IR/OpBase.td"

def BIR_Ref : TypeDef<BIR, "Ref"> {
  let summary = "A reference to a storage location";
  let description = [{
    The element type describes the value read or written at the location.
    The address width is independent of the element type.
  }];
  let mnemonic = "ref";
  let typeName = "ref";
  let parameters = (ins "::bir::Type":$elementType);
  let skipDefaultBuilders = 1;
  let builders = [
    TypeBuilderWithInferredContext<(ins "::bir::Type":$elementType), [{
      return $_get(elementType.getContext(), elementType);
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
}

#endif // BIR_IR_BUILTINTYPES_TD
