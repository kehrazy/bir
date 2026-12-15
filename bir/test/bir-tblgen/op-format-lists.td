// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// CHECK-LABEL: BranchList::parse(
// CHECK: parser.parseOptionalSuccessor(succ)
// CHECK: parser.parseSuccessor(succ)
// CHECK: result.addSuccessors(fullSuccessors);
// CHECK-LABEL: BranchList::print(
// CHECK: ::llvm::interleaveComma(getInstruction()->getSuccessors(), _odsPrinter);
def BranchList : TEST_Op<"branch_list", [Terminator]> {
  let successors = (successor VariadicSuccessor<AnySuccessor>:$dests);
  let assemblyFormat = "successors attr-dict";
}

// CHECK-LABEL: Branches::parse(
// CHECK: parser.parseSuccessor(destSuccessor)
// CHECK: parser.parseOptionalSuccessor(succ)
// CHECK: result.addSuccessors(destSuccessor);
// CHECK-NEXT: result.addSuccessors(othersSuccessors);
// CHECK-LABEL: Branches::print(
// CHECK: ::llvm::interleaveComma(getOthers(), _odsPrinter);
def Branches : TEST_Op<"branches", [Terminator]> {
  let successors = (successor AnySuccessor:$dest,
                              VariadicSuccessor<AnySuccessor>:$others);
  let assemblyFormat = "$dest `[` $others `]` attr-dict";
}

// CHECK-LABEL: ImplicitTerminatorOp::parse(
// CHECK: ensureTerminator(*bodyRegion, parser.getBuilder()
// CHECK: ensureTerminator(*region, parser.getBuilder()
// CHECK-LABEL: ImplicitTerminatorOp::print(
// CHECK: getBody().begin()->getTerminator()
// CHECK: region.begin()->getTerminator()
def ImplicitTerminatorOp : TEST_Op<"term", [
    SingleBlockImplicitTerminator<"ReturnOp">]> {
  let regions = (region AnyRegion:$body, VariadicRegion<AnyRegion>:$additional);
  let assemblyFormat = "$body `others` $additional attr-dict-with-keyword";
}

// CHECK-LABEL: NestedOperands::parse(
// CHECK: groupsOperandGroupSizes.push_back(groupsOperands.size() - curSize);
// CHECK: result.addAttribute("sizes", parser.getBuilder().getDenseI32ArrayAttr(groupsOperandGroupSizes));
// CHECK-LABEL: NestedOperands::print(
// CHECK: ::llvm::interleaveComma(getGroups(), _odsPrinter
// CHECK: ::llvm::interleaveComma(getGroups().getTypes(), _odsPrinter
def NestedOperands : TEST_Op<"nested_operands"> {
  let arguments = (ins VariadicOfVariadic<AnyValue, "sizes">:$groups,
                       BIR_DenseI32ArrayAttr:$sizes);
  let assemblyFormat = "`[` $groups `]` attr-dict `:` `[` type($groups) `]`";
}

// CHECK-LABEL: OptionalSignature::parse(
// CHECK: if (sourceTypes.size() > 1)
// CHECK-NEXT: expected at most one type for 'source' in functional type
// CHECK: if (resultTypes.size() != 1)
// CHECK-NEXT: expected one type for 'result' in functional type
def OptionalSignature : TEST_Op<"optional_signature"> {
  let arguments = (ins Optional<AnyValue>:$source);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "`(` $source `)` attr-dict `:` functional-type($source, $result)";
}

// CHECK-LABEL: SingleBlockOp::parse(
// CHECK: if (bodyRegion->empty()) bodyRegion->emplaceBlock();
// CHECK: if (region->empty()) region->emplaceBlock();
def SingleBlockOp : TEST_Op<"one_block", [SingleBlock]> {
  let regions = (region AnyRegion:$body, VariadicRegion<AnyRegion>:$additional);
  let assemblyFormat = "$body `others` $additional attr-dict-with-keyword";
}

// CHECK-LABEL: Symbol::parse(
// CHECK: parser.parseSymbolName(sym_nameAttr)
// CHECK: parser.parseOptionalSymbolName(aliasAttr)
// CHECK-LABEL: Symbol::print(
// CHECK: _odsPrinter.printSymbolName(getSymNameAttr().getValue());
// CHECK: _odsPrinter.printSymbolName(getAliasAttr().getValue());
def Symbol : TEST_Op<"symbol"> {
  let arguments = (ins BIR_SymbolNameAttr:$sym_name,
                       OptionalAttr<BIR_SymbolNameAttr>:$alias);
  let assemblyFormat = "$sym_name ($alias^)? attr-dict";
}
