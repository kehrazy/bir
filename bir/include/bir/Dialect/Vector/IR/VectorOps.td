//===- VectorOps.td - Vector operations --------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_DIALECT_VECTOR_IR_VECTOROPS_TD
#define BIR_DIALECT_VECTOR_IR_VECTOROPS_TD

include "bir/IR/BuiltinTypes.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def Vector : Dialect {
  let name = "vector";
  let cppNamespace = "::bir::vector";
}

class Vector_Op<string mnemonic, list<Trait> traits = []>
    : Op<Vector, mnemonic, traits> {
  let hasCustomAssemblyFormat = 1;
}

def Vector_Broadcast : Vector_Op<"broadcast", [NoMemoryEffect]> {
  let summary = "Broadcast a scalar or lower-rank vector";
  let description = [{
    Missing leading dimensions and source dimensions of size one are
    replicated to the corresponding result extent. Other dimensions and
    the element type are preserved.
  }];
  let arguments = (ins BitsLike:$source);
  let results = (outs BIR_Vector:$result);
  let hasVerifier = 1;
}

def Vector_MaskedLoad : Vector_Op<"maskedload", [
    PredOpTrait<"expected the referenced vector type",
      CPred<"::bir::getElementTypeOrSelf($base.getType()) == $result.getType()">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($result.getType())">>,
    PredOpTrait<"pass-through and result types must match",
      CPred<"$passThru.getType() == $result.getType()">>]> {
  let summary = "Load active vector elements";
  let description = [{
    A set mask bit reads the corresponding element of the referenced vector.
    A clear bit takes the element from passThru without accessing memory.
    The reference includes the starting address of the access.
  }];
  let arguments = (ins Arg<BIR_Ref, "base", [MemRead]>:$base,
                       BIR_Vector:$mask, BIR_Vector:$passThru);
  let results = (outs BIR_Vector:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$base, "::bir::Value":$mask,
                   "::bir::Value":$passThru), [{
      build($_builder, $_state, passThru.getType(), base, mask, passThru);
    }]>
  ];
}

def Vector_MaskedStore : Vector_Op<"maskedstore", [
    PredOpTrait<"expected the referenced vector type",
      CPred<"::bir::getElementTypeOrSelf($base.getType()) == $valueToStore.getType()">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($valueToStore.getType())">>]> {
  let summary = "Store active vector elements";
  let description = [{
    Only the elements selected by the mask are written. No read or write
    occurs at inactive addresses.
  }];
  let arguments = (ins Arg<BIR_Ref, "base", [MemWrite]>:$base,
                       BIR_Vector:$mask, BIR_Vector:$valueToStore);
}

#endif // BIR_DIALECT_VECTOR_IR_VECTOROPS_TD
