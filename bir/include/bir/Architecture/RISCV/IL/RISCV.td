//===- RISCV.td - RISCV instructions -----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
#define BIR_ARCHITECTURE_RISCV_IL_RISCV_TD

include "bir/IR/OpBase.td"
include "bir/Interfaces/ControlFlowInterfaces.td"

def RISCV : Dialect {
  let name = "riscv";
  let cppNamespace = "::bir::riscv";
}

class RISCV_Op<string mnemonic, list<Trait> traits = []>
    : Op<RISCV, mnemonic, traits>;

//===----------------------------------------------------------------------===//
// RV64 integer operations
//===----------------------------------------------------------------------===//

class RISCV_BinaryOp<string mnemonic, list<Trait> traits = []>
    : RISCV_Op<mnemonic, traits> {
  let arguments = (ins Bits<64>:$lhs, Bits<64>:$rhs);
  let results = (outs Bits<64>:$result);
}

def RISCV_Add : RISCV_BinaryOp<"add", [Commutative]>;
def RISCV_Sub : RISCV_BinaryOp<"sub">;

def RISCV_SLT : RISCV_BinaryOp<"slt"> {
  let summary = "Set the XLEN-wide result to one if lhs is less than rhs, signed";
}

def RISCV_SLTU : RISCV_BinaryOp<"sltu"> {
  let summary = "Set the XLEN-wide result to one if lhs is less than rhs, unsigned";
}

//===----------------------------------------------------------------------===//
// Control flow
//===----------------------------------------------------------------------===//

class RISCV_ControlFlowOp<string mnemonic>
    : RISCV_Op<mnemonic, [DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let extraClassDefinition = [{
    ::bir::ControlFlow $_cppClass::getControlFlow() {
      return getContext()->getOrLoadArchitecture<::bir::RISCV>()
          ->getControlFlow(*this);
    }
  }];
}

def RISCV_J : RISCV_ControlFlowOp<"j"> {
  let summary = "Jump to a resolved target address";
  let arguments = (ins BIR_IntegerAttr:$target);
  let builders = [
    OpBuilder<(ins "uint64_t":$target), [{
      build($_builder, $_state,
            $_builder.getIntegerAttr($_builder.getI64Type(),
                                      ::llvm::APInt(64, target)));
    }]>
  ];
  let hasVerifier = 1;
}

def RISCV_Ret : RISCV_ControlFlowOp<"ret"> {
  let summary = "Return through the link register";
}

#endif // BIR_ARCHITECTURE_RISCV_IL_RISCV_TD
