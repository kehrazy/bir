//===- RISCV.td - RISC-V instructions ----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
#define BIR_ARCHITECTURE_RISCV_IL_RISCV_TD

include "bir/Architecture/RISCV/IL/RISCVBase.td"

include "bir/IR/OpAsmInterface.td"
include "bir/Interfaces/DataFlowInterfaces.td"

class RISCV_Expression<string mnemonic, list<Trait> traits = []>
    : Op<RISCV, mnemonic, !listconcat([DefaultFallThrough,
        DeclareOpInterfaceMethods<OpAsmOpInterface, ["printPretty"]>], traits)>;

def RISCV_VectorLength : RISCV_Expression<"vl", [AttrSizedOperandSegments,
    VectorConfigurationInterface, NoMemoryEffect]> {
  let summary = "Choose a length and configure subsequent vector accesses";
  let description = [{
    The result has XLEN bits. An absent AVL requests maximum capacity. The
    vector type records lane width and capacity independently of the active
    length. A register layout is evaluated at run time. Preserve unsupported
    immediate layouts without inferring their element width.
  }];
  let arguments = (ins Optional<RISCV_XLen>:$avl, Optional<RISCV_XLen>:$layout,
                       BIR_TypeAttr:$vtype, OptionalAttr<BIR_IntegerAttr>:$log2LMUL,
                       BIR_UnitAttr:$tailAgnostic, BIR_UnitAttr:$maskAgnostic,
                       OptionalAttr<BIR_IntegerAttr>:$unsupported);
  let results = (outs RISCV_XLen:$result);
  let assemblyFormat = [{
    `(` (`avl` $avl^)? (`layout` $layout^)? `)` attr-dict `:` type($result)
  }];
  let hasVerifier = 1;
}

def RISCV_VectorGroup : Op<RISCV, "group", [
    DefaultFallThrough, NoMemoryEffect]> {
  let summary = "Address an aligned group of whole vector registers";
  let description = [{
    Each row denotes the contents of a physical register. Whole-register
    transfers use a fixed group size independently of VL and VTYPE.
  }];
  let arguments = (ins Variadic<RISCV_VReg>:$registers);
  let results = (outs BIR_Ref:$result);
  let assemblyFormat = "`(` $registers `)` `:` type($result) attr-dict";
  let hasVerifier = 1;
}

def RISCV_RegisterPair : Op<RISCV, "pair", [
    DefaultFallThrough, NoMemoryEffect,
    PredOpTrait<"expected two equal-width halves and a double-width reference",
      CPred<"$low.getType() == $high.getType() && "
            "::llvm::isa<::bir::IntegerType>(::bir::getElementTypeOrSelf($result.getType())) && "
            "::llvm::cast<::bir::IntegerType>($low.getType()).getWidth() * 2 == "
            "::llvm::cast<::bir::IntegerType>(::bir::getElementTypeOrSelf($result.getType())).getWidth()">>]> {
  let summary = "Address an even and odd integer register as one location";
  let arguments = (ins RISCV_XLen:$low, RISCV_XLen:$high);
  let results = (outs BIR_Ref:$result);
  let assemblyFormat = "`(` $low `,` $high `)` `:` type($result) attr-dict";
}

def RISCV_CSR : Op<RISCV, "csr", [
    DefaultFallThrough, NoMemoryEffect,
    PredOpTrait<"expected a reference to i32 or i64",
      SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($result.getType())",
                  RISCV_XLen.predicate>>]> {
  let summary = "Select a control and status register by its 12-bit number";
  let arguments = (ins BIR_IntegerAttr:$index);
  let results = (outs BIR_Ref:$result);
  let assemblyFormat = "`(` $index `)` `:` type($result) attr-dict";
  let hasVerifier = 1;
}

// A read-modify-write returns the value from a single CSR read. The mask
// matters even when the new value equals the old value, since individual
// fields can have write side effects.
class RISCV_CSRUpdate<string name> : Op<RISCV, name, [
    DefaultFallThrough,
    PredOpTrait<"expected the CSR, input and result to have the same width",
      CPred<"::bir::getElementTypeOrSelf($csr.getType()) == $input.getType() && "
            "$input.getType() == $result.getType()">>]> {
  let arguments = (ins Arg<BIR_Ref, "control and status register",
                           [MemRead, MemWrite]>:$csr, RISCV_XLen:$input);
  let results = (outs RISCV_XLen:$result);
  let assemblyFormat = "`(` $csr `,` $input `)` `:` type($result) attr-dict";
}

def RISCV_CSRSwap : RISCV_CSRUpdate<"csr_swap"> {
  let summary = "Atomically replace a CSR and return its previous contents";
}
def RISCV_CSRSet : RISCV_CSRUpdate<"csr_set"> {
  let summary = "Atomically set the masked CSR bits and return the previous contents";
}
def RISCV_CSRClear : RISCV_CSRUpdate<"csr_clear"> {
  let summary = "Atomically clear the masked CSR bits and return the previous contents";
}

// Conservatively order accesses to the default resource. Each mask
// identifies the device input, device output, read and write sets.
def RISCV_Fence : Op<RISCV, "fence", [
    DefaultFallThrough, MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Order predecessor accesses before successor accesses";
  let description = [{
    Keep the four-bit mode and both access masks, including the distinction
    between FENCE.TSO and a full read/write fence.
  }];
  let arguments = (ins BIR_IntegerAttr:$mode, BIR_IntegerAttr:$predecessor,
                       BIR_IntegerAttr:$successor);
  let assemblyFormat = "$mode `,` $predecessor `,` $successor attr-dict";
  let hasVerifier = 1;
}

def RISCV_FenceI : Op<RISCV, "fence_i", [
    DefaultFallThrough, MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Synchronize instruction fetch with prior stores on this hart";
  let assemblyFormat = "attr-dict";
}

#endif // BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
