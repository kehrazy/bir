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
include "mlir/IR/EnumAttr.td"

def Vector : Dialect {
  let name = "vector";
  let useStrictPropertiesInAssemblyFormat = 0;
  let cppNamespace = "::bir::vector";
}

class Vector_Op<string mnemonic, list<Trait> traits = []>
    : Op<Vector, mnemonic, !listconcat([DefaultFallThrough], traits)>;

def COMBINING_KIND_ADD : I32EnumCase<"ADD", 0, "add">;
def COMBINING_KIND_MUL : I32EnumCase<"MUL", 1, "mul">;
def COMBINING_KIND_MINUI : I32EnumCase<"MINUI", 2, "minui">;
def COMBINING_KIND_MINSI : I32EnumCase<"MINSI", 3, "minsi">;
def COMBINING_KIND_MINNUMF : I32EnumCase<"MINNUMF", 4, "minnumf">;
def COMBINING_KIND_MAXUI : I32EnumCase<"MAXUI", 5, "maxui">;
def COMBINING_KIND_MAXSI : I32EnumCase<"MAXSI", 6, "maxsi">;
def COMBINING_KIND_MAXNUMF : I32EnumCase<"MAXNUMF", 7, "maxnumf">;
def COMBINING_KIND_AND : I32EnumCase<"AND", 8, "and">;
def COMBINING_KIND_OR  : I32EnumCase<"OR", 9, "or">;
def COMBINING_KIND_XOR : I32EnumCase<"XOR", 10, "xor">;
def COMBINING_KIND_MINIMUMF : I32EnumCase<"MINIMUMF", 11, "minimumf">;
def COMBINING_KIND_MAXIMUMF : I32EnumCase<"MAXIMUMF", 12, "maximumf">;
def COMBINING_KIND_MINIMUMNUMF : I32EnumCase<"MINIMUMNUMF", 13, "minimumnumf">;
def COMBINING_KIND_MAXIMUMNUMF : I32EnumCase<"MAXIMUMNUMF", 14, "maximumnumf">;

def CombiningKind : I32Enum<
    "CombiningKind",
    "Kind of combining function for contractions and reductions",
    [COMBINING_KIND_ADD, COMBINING_KIND_MUL, COMBINING_KIND_MINUI,
     COMBINING_KIND_MINSI, COMBINING_KIND_MINNUMF, COMBINING_KIND_MAXUI,
     COMBINING_KIND_MAXSI, COMBINING_KIND_MAXNUMF, COMBINING_KIND_AND,
     COMBINING_KIND_OR, COMBINING_KIND_XOR,
     COMBINING_KIND_MAXIMUMF, COMBINING_KIND_MINIMUMF,
     COMBINING_KIND_MAXIMUMNUMF, COMBINING_KIND_MINIMUMNUMF]> {
  let cppNamespace = "::bir::vector";
}

def Vector_CombiningKindAttr : EnumAttr<Vector, CombiningKind, "kind">;

def Vector_Reduction : Vector_Op<"reduction", [NoMemoryEffect,
    OptionalTypesMatchWith<"expected result and accumulator types to match",
                           "result", "acc", "$_self">]> {
  let summary = "Reduce a rank-one vector to a scalar";
  let description = [{
    Combine the elements and optional scalar accumulator using the given
    MLIR vector combining kind. Integer addition and multiplication wrap at
    the element width. Floating-point addition and multiplication start
    with the accumulator, if present, and proceed in lane order.
  }];
  let arguments = (ins Vector_CombiningKindAttr:$kind, BIR_Vector:$vector,
                       Optional<BIR_Numeric>:$acc);
  let results = (outs BIR_Numeric:$result);
  let builders = [
    OpBuilder<(ins "::bir::vector::CombiningKind":$kind,
                   "::bir::Value":$vector, CArg<"::bir::Value", "{}">:$acc), [{
      auto type = ::llvm::cast<::bir::VectorType>(vector.getType());
      auto attr = ::bir::vector::CombiningKindAttr::get($_builder.getContext(), kind);
      build($_builder, $_state, type.getElementType(), attr, vector, acc);
    }]>
  ];
  let hasVerifier = 1;
  let assemblyFormat = [{
    `<` enum($kind) `>` `` `(` $vector (`,` $acc^)? `)` `:` type($result) attr-dict
  }];
}

def Vector_MultiDimReduction : Vector_Op<"multi_reduction", [
    NoMemoryEffect, AllTypesMatch<["result", "acc"]>]> {
  let summary = "Reduce selected dimensions of a vector into an accumulator";
  let description = [{
    Combine elements along the listed dimensions using the same combining
    kinds as vector.reduction. Start with the accumulator and visit source
    elements in row-major order. The remaining dimensions retain their
    original order. Reducing every dimension produces a scalar.

    ```bir
    vector.multi_reduction<add>(a : vector<4x8x16xi32>, acc) [1] : vector<4x16xi32>
    ```
  }];
  let arguments = (ins Vector_CombiningKindAttr:$kind, BIR_Vector:$source,
                       BIR_Numeric:$acc, BIR_DenseI64ArrayAttr:$reduction_dims);
  let results = (outs BIR_Numeric:$result);
  let builders = [
    OpBuilder<(ins "::bir::vector::CombiningKind":$kind,
                   "::bir::Value":$source, "::bir::Value":$acc,
                   "::llvm::ArrayRef<int64_t>":$reductionDims), [{
      auto attr = ::bir::vector::CombiningKindAttr::get($_builder.getContext(), kind);
      build($_builder, $_state, acc.getType(), attr, source, acc,
            $_builder.getDenseI64ArrayAttr(reductionDims));
    }]>
  ];
  let assemblyFormat = [{
    `<` enum($kind) `>` `` `(` $source `,` $acc `)`
    custom<ReductionDims>($reduction_dims) `:` type($result) attr-dict
  }];
  let hasVerifier = 1;
}

def Vector_Broadcast : Vector_Op<"broadcast", [NoMemoryEffect]> {
  let summary = "Broadcast a scalar or lower-rank vector";
  let description = [{
    Missing leading dimensions and source dimensions of size one are
    replicated to the corresponding result extent. Other dimensions and
    the element type are preserved.
  }];
  let arguments = (ins BIR_Numeric:$source);
  let results = (outs BIR_Vector:$result);
  let hasVerifier = 1;
  let assemblyFormat = "`(` $source `)` `:` type($result) attr-dict";
}

def Vector_Step : Vector_Op<"step", [NoMemoryEffect]> {
  let summary = "Produce the sequence of lane indices from zero to N-1";
  let description = [{
    The result is a rank-one vector of integers at least eight bits wide.
    Each lane index is truncated to the result element width.
  }];
  let results = (outs BIR_Vector:$result);
  let hasVerifier = 1;
  let assemblyFormat = "`(` `)` `:` type($result) attr-dict";
}

def Vector_Shuffle : Vector_Op<"shuffle", [NoMemoryEffect]> {
  let summary = "Select rows from two fixed vectors";
  let description = [{
    The mask indexes the leading dimension of v1 followed by that of v2.
    An index of -1 produces poison. All trailing dimensions and the element
    type are preserved. The mask length determines the leading result size.

    A rank-one vector of unsigned indices can supply the mask at run time.
    An out-of-bounds index produces poison in that row.
  }];
  let arguments = (ins BIR_Vector:$v1, BIR_Vector:$v2,
                       OptionalAttr<BIR_DenseI64ArrayAttr>:$mask,
                       Optional<BIR_Vector>:$indices);
  let results = (outs BIR_Vector:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$v1, "::bir::Value":$v2,
                   "::llvm::ArrayRef<int64_t>":$mask), [{
      auto type = ::llvm::cast<::bir::VectorType>(v1.getType());
      ::llvm::SmallVector<int64_t> shape(type.getShape());
      shape.front() = mask.size();
      auto result = $_builder.getVectorType(shape, type.getElementType());
      build($_builder, $_state, result, v1, v2,
            $_builder.getDenseI64ArrayAttr(mask));
    }]>,
    OpBuilder<(ins "::bir::Value":$v1, "::bir::Value":$v2,
                   "::bir::Value":$indices), [{
      auto type = ::llvm::cast<::bir::VectorType>(v1.getType());
      ::llvm::SmallVector<int64_t> shape(type.getShape());
      shape.front() = ::llvm::cast<::bir::VectorType>(indices.getType()).getShape().front();
      auto result = $_builder.getVectorType(shape, type.getElementType());
      build($_builder, $_state, result, v1, v2, nullptr, indices);
    }]>
  ];
  let hasVerifier = 1;
  let assemblyFormat = [{
    `(` $v1 `,` $v2 (`,` $indices^)? `)` `:` type($result) attr-dict
  }];
}

class Vector_CompactOp<string mnemonic> : Vector_Op<mnemonic, [
    NoMemoryEffect,
    PredOpTrait<"expected matching source, pass-through and result types",
      CPred<"$source.getType() == $result.getType() && "
            "$passThru.getType() == $result.getType()">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($result.getType())">>]> {
  let arguments = (ins BIR_Vector:$source, BIR_Vector:$mask,
                       BIR_Vector:$passThru);
  let results = (outs BIR_Vector:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$source, "::bir::Value":$mask,
                   "::bir::Value":$passThru), [{
      build($_builder, $_state, source.getType(), source, mask, passThru);
    }]>
  ];
  let assemblyFormat = [{
    `(` $source `,` $mask `,` $passThru `)` `:` type($result) attr-dict
  }];
}

def Vector_Compress : Vector_CompactOp<"compress"> {
  let summary = "Pack selected elements into consecutive low lanes";
  let description = [{
    For each innermost dimension, copy the elements selected by the mask
    in source order, starting at lane zero. The remaining high lanes come
    from the corresponding positions of passThru. This follows the operand
    order and pass-through semantics of llvm.experimental.vector.compress.
  }];
}

def Vector_Expand : Vector_CompactOp<"expand"> {
  let summary = "Unpack consecutive low lanes into selected positions";
  let description = [{
    For each innermost dimension, consume one source element per set mask
    bit, in increasing lane order. A clear bit copies the corresponding
    element of passThru without consuming a source element.
  }];
}

class Vector_MaskedLoadOp<string mnemonic> : Vector_Op<mnemonic, [
    PredOpTrait<"expected the referenced vector type",
      CPred<"::bir::getElementTypeOrSelf($base.getType()) == $result.getType()">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($result.getType())">>,
    PredOpTrait<"pass-through and result types must match",
      CPred<"$passThru.getType() == $result.getType()">>]> {
  let arguments = (ins Arg<BIR_Ref, "base", [MemRead]>:$base,
                       BIR_Vector:$mask, BIR_Vector:$passThru);
  let results = (outs BIR_Vector:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$base, "::bir::Value":$mask,
                   "::bir::Value":$passThru), [{
      build($_builder, $_state, passThru.getType(), base, mask, passThru);
    }]>
  ];
  let assemblyFormat = [{
    `(` $base `,` $mask `,` $passThru `)` `:` type($result) attr-dict
  }];
}

def Vector_MaskedLoad : Vector_MaskedLoadOp<"maskedload"> {
  let summary = "Load active vector elements";
  let description = [{
    A set mask bit reads the corresponding element of the referenced vector.
    A clear bit takes the element from passThru without accessing memory.
    The reference includes the starting address of the access.
  }];
}

def Vector_ExpandLoad : Vector_MaskedLoadOp<"expandload"> {
  let summary = "Load consecutive elements into selected vector lanes";
  let description = [{
    Advance the memory position once for each set mask bit, consuming
    elements in order along the innermost dimension. A clear bit uses the
    corresponding passThru element and performs no access.
  }];
}

class Vector_MaskedStoreOp<string mnemonic> : Vector_Op<mnemonic, [
    PredOpTrait<"expected the referenced vector type",
      CPred<"::bir::getElementTypeOrSelf($base.getType()) == $valueToStore.getType()">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($valueToStore.getType())">>]> {
  let arguments = (ins Arg<BIR_Ref, "base", [MemWrite]>:$base,
                       BIR_Vector:$mask, BIR_Vector:$valueToStore);
  let assemblyFormat = [{
    `(` $base `,` $mask `,` $valueToStore `)` attr-dict
  }];
}

def Vector_MaskedStore : Vector_MaskedStoreOp<"maskedstore"> {
  let summary = "Store active vector elements";
  let description = [{
    Only the elements selected by the mask are written. No read or write
    occurs at inactive addresses.
  }];
}

def Vector_CompressStore : Vector_MaskedStoreOp<"compressstore"> {
  let summary = "Store selected vector elements at consecutive addresses";
  let description = [{
    Write the selected elements in order along the innermost dimension.
    A clear mask bit neither writes memory nor advances the destination.
    The number of elements written equals the population count of the mask.
  }];
}

class Vector_IndexedMemoryOp<string mnemonic, list<Trait> traits = []>
    : Vector_Op<mnemonic, !listconcat(traits, [
    PredOpTrait<"expected one integer byte offset per element",
      CPred<"::bir::isBitsLike($indices.getType()) && "
            "::bir::getMaskType($indices.getType()) == "
            "::bir::getMaskType($value.getType())">>,
    PredOpTrait<"expected one mask bit per element",
      CPred<"$mask.getType() == ::bir::getMaskType($value.getType())">>,
    PredOpTrait<"expected vector elements to match the referenced type",
      CPred<"::bir::getElementTypeOrSelf($base.getType()) == "
            "::llvm::cast<::bir::VectorType>($value.getType()).getElementType()">>])>;

def Vector_Gather : Vector_IndexedMemoryOp<"gather", [
    PredOpTrait<"pass-through and result types must match",
      CPred<"$value.getType() == $result.getType()">>]> {
  let summary = "Gather selected elements from non-contiguous addresses";
  let description = [{
    Each active lane reads one element at the base address plus the signed
    byte offset in indices. Inactive lanes take their pass-through element
    from value without accessing memory.
  }];
  let arguments = (ins Arg<BIR_Ref, "base", [MemRead]>:$base,
                       BIR_Vector:$indices, BIR_Vector:$mask, BIR_Vector:$value);
  let results = (outs BIR_Vector:$result);
  let builders = [
    OpBuilder<(ins "::bir::Value":$base, "::bir::Value":$indices,
                   "::bir::Value":$mask, "::bir::Value":$passThru), [{
      build($_builder, $_state, passThru.getType(), base, indices, mask, passThru);
    }]>
  ];
  let assemblyFormat = [{
    `(` $base `,` $indices `,` $mask `,` $value `)` `:` type($result) attr-dict
  }];
}

def Vector_Scatter : Vector_IndexedMemoryOp<"scatter"> {
  let summary = "Scatter selected elements to non-contiguous addresses";
  let description = [{
    Each active lane writes one element at the base address plus the signed
    byte offset in indices. Overlapping writes take effect in increasing
    lane order. Inactive lanes perform no access.
  }];
  let arguments = (ins Arg<BIR_Ref, "base", [MemWrite]>:$base,
                       BIR_Vector:$indices, BIR_Vector:$mask, BIR_Vector:$value);
  let assemblyFormat = [{
    `(` $base `,` $indices `,` $mask `,` $value `)` attr-dict
  }];
}

#endif // BIR_DIALECT_VECTOR_IR_VECTOROPS_TD
