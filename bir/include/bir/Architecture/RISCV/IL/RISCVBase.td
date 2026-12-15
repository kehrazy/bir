//===- RISCVBase.td - RISC-V IL constraints ----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_RISCVBASE_TD
#define BIR_ARCHITECTURE_RISCV_IL_RISCVBASE_TD

include "bir/IR/BuiltinTypes.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def RISCV : Dialect {
  let name = "riscv";
  let cppNamespace = "::bir::riscv";
}

def RISCV_XLen : Type<Or<[Bits<32>.predicate, Bits<64>.predicate]>,
                         "i32 or i64", "::bir::IntegerType">;

def RISCV_ControlRef : Type<And<[BIR_Ref.predicate,
    SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($_self)", RISCV_XLen.predicate>]>,
    "reference to a control register of type i32 or i64", "::bir::RefType">;

class RISCV_Field<int lo, int hi> : BIR_Attr<"::bir::IntegerAttr",
    "i8 field between " # lo # " and " # hi> {
  let predicate = And<[BIR_IntegerAttr.predicate,
    CPred<"::llvm::cast<::bir::IntegerAttr>($_self).getType().getWidth() == 8">,
    CPred<"::llvm::cast<::bir::IntegerAttr>($_self).getValue().uge(" # lo # ")">,
    CPred<"::llvm::cast<::bir::IntegerAttr>($_self).getValue().ule(" # hi # ")">]>;
}

class RISCV_Memory<int size> : Type<And<[BIR_Ref.predicate,
    SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($_self)", Bits<size>.predicate>]>,
    "reference to i" # size, "::bir::RefType">;

def RISCV_FLen : Type<Or<[RISCV_XLen.predicate, Bits<128>.predicate]>,
                         "i32, i64 or i128", "::bir::IntegerType">;

def RISCV_VReg : Type<And<[BIR_Vector.predicate,
    SubstLeaves<"$_self", "::llvm::cast<::bir::VectorType>($_self).getElementType()",
                Bits<8>.predicate>]>,
    "vector register storage", "::bir::VectorType">;

#endif // BIR_ARCHITECTURE_RISCV_IL_RISCVBASE_TD
