// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s --check-prefix=DEF

include "bir/IR/OpBase.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// DEF-LABEL: Copy::getEffects(
// DEF: idx = getODSOperandIndexAndLength(0).first
// DEF-NEXT: ::bir::MemoryEffects::Read::get(), &getInstruction()->getOpOperand(idx), 0
// DEF: idx = getODSOperandIndexAndLength(1).first
// DEF-NEXT: ::bir::MemoryEffects::Write::get(), &getInstruction()->getOpOperand(idx), 1
// DEF: idx = getODSResultIndexAndLength(0).first
// DEF-NEXT: ::bir::MemoryEffects::Allocate::get(), ::bir::Value(getInstruction()->getResult(idx))
// DEF-LABEL: Copy::parsePropertiesFromKeyValueList(
// DEF: if (!seen_operandSegmentSizes)
// DEF: missing required property: operandSegmentSizes
// DEF: if (!seen_resultSegmentSizes)
// DEF: missing required property: resultSegmentSizes
def Copy : TEST_Op<"copy", [AttrSizedOperandSegments, AttrSizedResultSegments]> {
  let arguments = (ins Arg<Variadic<AnyValue>, "", [MemRead]>:$sources,
                       Arg<Variadic<AnyValue>, "", [MemWriteAt<1>]>:$sinks);
  let results = (outs Res<Variadic<AnyValue>, "", [MemAlloc]>:$buffers,
                      Variadic<AnyValue>:$values);
  let assemblyFormat = [{
    operands prop-dict attr-dict `:` functional-type(operands, results)
  }];
}

// DECL-LABEL: class Transfer :
// DECL: ::bir::OpOperand &getDestinationMutable()
// DECL: getOpOperand(getODSOperandIndexAndLength(1).first)
// DECL: static Transfer create(::bir::OpBuilder &odsBuilder, ::bir::ValueRange sources
// DECL: static Transfer create(::bir::OpBuilder &odsBuilder, ::bir::Location odsLoc
// DECL: static ::bir::ParseResult parse(
// DECL: ::llvm::LogicalResult verify();

// DEF-LABEL: void Transfer::build(
// DEF: odsState.addOperands(sources);
// DEF-NEXT: odsState.addOperands(destination);
// DEF-LABEL: Transfer Transfer::create(
// DEF: build(odsBuilder, odsState, sources, destination);
def Transfer : TEST_Op<"transfer"> {
  let arguments = (ins Variadic<AnyValue>:$sources, AnyValue:$destination);
  let builders = [
    OpBuilder<(ins "::bir::ValueRange":$sources, "::bir::Value":$destination), [{
      $_state.addOperands(sources);
      $_state.addOperands(destination);
    }]>
  ];
  let skipDefaultBuilders = 1;
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}
