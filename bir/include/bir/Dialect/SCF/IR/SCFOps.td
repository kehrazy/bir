//===- SCFOps.td - Structured control flow -----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_DIALECT_SCF_IR_SCFOPS_TD
#define BIR_DIALECT_SCF_IR_SCFOPS_TD

include "bir/IR/OpBase.td"
include "bir/IR/OpAsmInterface.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def SCF : Dialect {
  let name = "scf";
  let cppNamespace = "::bir::scf";
}

class SCF_Op<string mnemonic, list<Trait> traits = []>
    : Op<SCF, mnemonic, traits> {
  let hasVerifier = 1;
}

def SCF_ExecuteRegion : SCF_Op<"execute_region", [OpAsmOpInterface, RecursiveMemoryEffects,
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    DeclareOpInterfaceMethods<RegionBranchOpInterface>]> {
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    static ::llvm::StringRef getDefaultDialect() { return "scf"; }
  }];
  let summary = "Execute the statements of a region exactly once";
  let description = [{
    A region groups ordered effects into a single expression. Its final
    yield supplies the results, which may be empty.
  }];
  let results = (outs Variadic<AnyValue>:$results);
  let regions = (region SizedRegion<1>:$region);
  let skipDefaultBuilders = 1;
  let builders = [
    OpBuilder<(ins
      "::llvm::function_ref<void(::bir::OpBuilder &, ::bir::Location)>":$bodyBuilder)>
  ];
}

def SCF_If : SCF_Op<"if", [OpAsmOpInterface, RecursiveMemoryEffects,
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    DeclareOpInterfaceMethods<RegionBranchOpInterface>]> {
  let hasCustomAssemblyFormat = 1;
  let summary = "Execute the selected region and return its yielded values";
  let description = [{
    The condition is evaluated once. Only the selected block executes,
    including any loads or stores in its expressions. Both blocks must yield
    the same types. The else block may be omitted for a statement.
  }];
  let arguments = (ins Bits<1>:$condition);
  let results = (outs Variadic<AnyValue>:$results);
  let regions = (region SizedRegion<1>:$thenRegion,
                        MaxSizedRegion<1>:$elseRegion);
  let skipDefaultBuilders = 1;
  let builders = [
    OpBuilder<(ins "::bir::Value":$condition,
      "::llvm::function_ref<void(::bir::OpBuilder &, ::bir::Location)>":$thenBuilder,
      CArg<"::llvm::function_ref<void(::bir::OpBuilder &, ::bir::Location)>",
           "nullptr">:$elseBuilder)>
  ];
  let extraClassDeclaration = [{
    static ::llvm::StringRef getDefaultDialect() { return "scf"; }
    ::bir::Block *thenBlock() { return &getThenRegion().front(); }
    ::bir::Block *elseBlock() {
      return getElseRegion().empty() ? nullptr : &getElseRegion().front();
    }
  }];
}

def SCF_Condition : SCF_Op<"condition", [DefaultFallThrough, NoMemoryEffect, Terminator]> {
  let summary = "Continue a while loop when the condition is true";
  let arguments = (ins Bits<1>:$condition);
  let assemblyFormat = "`(` $condition `)` attr-dict";
}

def SCF_While : SCF_Op<"while", [OpAsmOpInterface, RecursiveMemoryEffects,
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    DeclareOpInterfaceMethods<RegionBranchOpInterface>]> {
  let summary = "Repeat a pair of regions until the condition is false";
  let description = [{
    Execute the before region and evaluate its scf.condition. A false
    condition exits the loop. Otherwise, execute the after region and
    return to the before region on scf.yield. Each iteration evaluates
    its loads anew. Stores carry state between iterations.
  }];
  let regions = (region SizedRegion<1>:$before, SizedRegion<1>:$after);
  let skipDefaultBuilders = 1;
  let builders = [
    OpBuilder<(ins
      "::llvm::function_ref<void(::bir::OpBuilder &, ::bir::Location)>":$beforeBuilder,
      "::llvm::function_ref<void(::bir::OpBuilder &, ::bir::Location)>":$afterBuilder)>
  ];
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    static ::llvm::StringRef getDefaultDialect() { return "scf"; }
  }];
}

def SCF_IndexSwitch : SCF_Op<"index_switch", [
    OpAsmOpInterface, RecursiveMemoryEffects,
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    DeclareOpInterfaceMethods<RegionBranchOpInterface>]> {
  let summary = "Select a region by an integer argument";
  let description = [{
    Evaluate the argument once and execute the region whose case value
    matches its bits, or the default region if there is no match.
    Each region yields the same result types. Case labels are distinct
    after conversion to the width of the argument.
  }];
  let arguments = (ins AnyBits:$arg, BIR_DenseI64ArrayAttr:$cases);
  let results = (outs Variadic<AnyValue>:$results);
  let regions = (region SizedRegion<1>:$defaultRegion,
                        VariadicRegion<SizedRegion<1>>:$caseRegions);
  let assemblyFormat = [{
    `(` $arg `)` attr-dict (`->` type($results)^)?
    `` custom<SwitchCases>($cases, $caseRegions, $defaultRegion)
  }];
  let skipDefaultBuilders = 1;
  let builders = [
    OpBuilder<(ins "::bir::Value":$arg, "::llvm::ArrayRef<int64_t>":$cases,
      "::llvm::function_ref<void(int64_t)>":$caseBuilder,
      "::llvm::function_ref<void()>":$defaultBuilder)>
  ];
  let extraClassDeclaration = [{
    static ::llvm::StringRef getDefaultDialect() { return "scf"; }
  }];
}

def SCF_Yield : SCF_Op<"yield", [DefaultFallThrough, NoMemoryEffect, Terminator]> {
  let summary = "Return expressions to the enclosing structured operation";
  let arguments = (ins Variadic<AnyValue>:$values);
  let assemblyFormat = "($values^)? attr-dict";
  let builders = [OpBuilder<(ins), [{ build($_builder, $_state, ::bir::ValueRange{}); }]>];
}

#endif // BIR_DIALECT_SCF_IR_SCFOPS_TD
