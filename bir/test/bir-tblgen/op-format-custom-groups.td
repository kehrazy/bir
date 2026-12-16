// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// CHECK-LABEL: Branch::parse(
// CHECK: parseBranchTargets(parser, targetsSuccessors)
// CHECK-LABEL: Branch::print(
// CHECK: printBranchTargets(_odsPrinter, *this, getTargets())
def Branch : TEST_Op<"branch"> {
  let successors = (successor VariadicSuccessor<AnySuccessor>:$targets);
  let assemblyFormat = "custom<BranchTargets>($targets) attr-dict";
}

// CHECK-LABEL: Call::parse(
// CHECK: parseCallArguments(parser, result.getOrAddProperties<Call::Properties>().callee,
// CHECK-SAME: aliasAttr, argsOperands, argsTypes)
// CHECK-LABEL: Call::print(
// CHECK: printCallArguments(_odsPrinter, *this, getProperties().callee,
// CHECK-SAME: getAliasAttr(), getArgs(), getArgs().getTypes())
def Call : TEST_Op<"call"> {
  let arguments = (ins Variadic<AnyValue>:$args, BIR_AttrProp:$callee,
                       OptionalAttr<BIR_StringAttr>:$alias);
  let assemblyFormat = [{
    custom<CallArguments>($callee, $alias, $args, type($args)) attr-dict
  }];
}

// CHECK-LABEL: CollectRegions::parse(
// CHECK: for (auto &region : fullRegions)
// CHECK-NEXT: if (region->empty()) region->emplaceBlock();
def CollectRegions : TEST_Op<"collect_regions", [SingleBlock]> {
  let regions = (region VariadicRegion<AnyRegion>:$bodies);
  let assemblyFormat = "regions attr-dict-with-keyword";
}

// CHECK-LABEL: NamedGroups::parse(
// CHECK: parser.parseSymbolName(sym_nameAttr)
// CHECK: parser.parseOptionalKeyword("fast")
// CHECK: result.addAttribute("fast", parser.getBuilder().getUnitAttr())
// CHECK: if (labelAttr) result.addAttribute("label", labelAttr)
// CHECK-LABEL: NamedGroups::print(
// CHECK: _odsPrinter.printSymbolName(getSymNameAttr().getValue())
def NamedGroups : TEST_Op<"named_groups"> {
  let arguments = (ins BIR_SymbolNameAttr:$sym_name, BIR_UnitAttr:$fast,
                       OptionalAttr<BIR_StringAttr>:$label);
  let assemblyFormat = [{
    $sym_name oilist(`fast` $fast | `label` `=` $label) attr-dict
  }];
}

// CHECK-LABEL: Nested::parse(
// CHECK: parseGroups(parser, valuesOperandGroups, valuesTypeGroups)
// CHECK-LABEL: Nested::print(
// CHECK: printGroups(_odsPrinter, *this, getValues(), getValues().getTypes())
def Nested : TEST_Op<"nested"> {
  let arguments = (ins VariadicOfVariadic<AnyValue, "sizes">:$values,
                       BIR_DenseI32ArrayAttr:$sizes);
  let assemblyFormat = [{
    custom<Groups>($values, type($values)) attr-dict
  }];
}

// CHECK-LABEL: TerminatedRegions::parse(
// CHECK: for (auto &region : fullRegions)
// CHECK-NEXT: ensureTerminator(*region, parser.getBuilder(),
def TerminatedRegions : TEST_Op<"terminated_regions", [
    SingleBlockImplicitTerminator<"Return">]> {
  let regions = (region VariadicRegion<AnyRegion>:$bodies);
  let assemblyFormat = "regions attr-dict-with-keyword";
}
