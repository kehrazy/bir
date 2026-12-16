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

def BIR_Function : TypeDef<BIR, "Function"> {
  let summary = "Map from a list of inputs to a list of results";
  let mnemonic = "function";
  let typeName = "function";
  let parameters = (ins ArrayRefParameter<"::bir::Type">:$inputs,
                        ArrayRefParameter<"::bir::Type">:$results);
  let extraClassDeclaration = [{
    unsigned getNumInputs() const { return getInputs().size(); }
    ::bir::Type getInput(unsigned i) const { return getInputs()[i]; }
    unsigned getNumResults() const { return getResults().size(); }
    ::bir::Type getResult(unsigned i) const { return getResults()[i]; }
  }];
  let hasCustomAssemblyFormat = 1;
}

def BIR_Float : TypeDef<BIR, "Float"> {
  let summary = "A binary floating-point type with LLVM APFloat semantics";
  let description = [{
    The format determines both the width and the representation of constants.
    In particular, bf16 has the exponent range of f32 and is distinct from
    IEEE binary16 even though both occupy 16 bits.
  }];
  let mnemonic = "f";
  let typeName = "float";
  let extraClassDeclaration = [{
    static FloatType getF4E2M1FN(::bir::BIRContext *context);
    static FloatType getF6E2M3FN(::bir::BIRContext *context);
    static FloatType getF6E3M2FN(::bir::BIRContext *context);
    static FloatType getF8E4M3FN(::bir::BIRContext *context);
    static FloatType getF8E5M2(::bir::BIRContext *context);
    static FloatType getF8E5M3FNU(::bir::BIRContext *context);
    static FloatType getBF16(::bir::BIRContext *context);
    unsigned getWidth() const;
    const ::llvm::fltSemantics &getFloatSemantics() const;
  }];
  let parameters = (ins "::llvm::APFloat::Semantics":$format);
  let skipDefaultBuilders = 1;
  let builders = [
    TypeBuilder<(ins "unsigned":$width), [{
      switch (width) {
      case 16: return $_get($_ctxt, ::llvm::APFloat::S_IEEEhalf);
      case 32: return $_get($_ctxt, ::llvm::APFloat::S_IEEEsingle);
      case 64: return $_get($_ctxt, ::llvm::APFloat::S_IEEEdouble);
      case 80: return $_get($_ctxt, ::llvm::APFloat::S_x87DoubleExtended);
      default: llvm_unreachable("unsupported floating-point width");
      }
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
}

def BIR_DynamicFloat : TypeDef<BIR, "DynamicFloat"> {
  let summary = "A floating-point vector element with runtime-selected format";
  let description = [{
    In `vector<?xf?>`, the operation is floating-point even when neither
    the number of lanes nor the floating-point format is statically known.
    No concrete APFloat semantics or bit width can be assumed.
  }];
  let mnemonic = "f?";
  let typeName = "dynamic_float";
  let hasCustomAssemblyFormat = 1;
}

def BIR_Vector : TypeDef<BIR, "Vector"> {
  let summary = "A shaped collection of numeric elements";
  let description = [{
    A dimension of -1 denotes a dynamic extent. A machine may also select
    the element width at run time, independently of the shape.
  }];
  let mnemonic = "vector";
  let typeName = "vector";
  let extraClassDeclaration = [{
    static constexpr int64_t kDynamic = -1;
  }];
  let parameters = (ins ArrayRefParameter<"int64_t">:$shape,
                        "::bir::Type":$elementType);
  let skipDefaultBuilders = 1;
  let builders = [
    TypeBuilderWithInferredContext<(ins "::llvm::ArrayRef<int64_t>":$shape,
                                      "::bir::Type":$elementType), [{
      assert(!shape.empty() && "expected a vector shape");
      assert(::llvm::all_of(shape, [](int64_t size) {
        return size > 0 || size == kDynamic;
      }) && "invalid vector dimension");
      assert((::llvm::isa<::bir::IntegerType, ::bir::FloatType,
                          ::bir::DynamicFloatType, ::bir::NoneType>(elementType)) &&
             "expected numeric elements or unknown element width");
      return $_get(elementType.getContext(), shape, elementType);
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
}

def BitsLike : Type<CPred<"::bir::isBitsLike($_self)">,
                    "bit string or vector", "::bir::Type">;

def BIR_FloatLike : Type<CPred<"::bir::isFloatLike($_self)">,
                     "float or vector of floats", "::bir::Type">;

def BIR_Numeric : Type<Or<[BitsLike.predicate, BIR_FloatLike.predicate]>,
                    "scalar or vector of numeric elements", "::bir::Type">;

#endif // BIR_IR_BUILTINTYPES_TD
