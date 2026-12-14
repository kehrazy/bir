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

def BIR_Vector : TypeDef<BIR, "Vector"> {
  let summary = "A shaped collection of bit strings";
  let description = [{
    A dimension of -1 denotes a dynamic extent. A machine may also select
    the element width at run time, independently of the shape.
  }];
  let mnemonic = "vector";
  let typeName = "vector";
  let parameters = (ins ArrayRefParameter<"int64_t">:$shape,
                        "::bir::Type":$elementType);
  let skipDefaultBuilders = 1;
  let builders = [
    TypeBuilderWithInferredContext<(ins "::llvm::ArrayRef<int64_t>":$shape,
                                      "::bir::Type":$elementType), [{
      assert(!shape.empty() && "expected a vector shape");
      assert(::llvm::all_of(shape, [](int64_t size) {
        return size > 0 || size == -1;
      }) && "invalid vector dimension");
      assert((::llvm::isa<::bir::IntegerType, ::bir::NoneType>(elementType)) &&
             "expected an integer or unknown element width");
      return $_get(elementType.getContext(), shape, elementType);
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
}

def BitsLike : Type<CPred<"::llvm::isa<::bir::IntegerType, ::bir::VectorType>($_self)">,
                    "bit string or vector", "::bir::Type">;

#endif // BIR_IR_BUILTINTYPES_TD
