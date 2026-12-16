// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"
include "mlir/IR/EnumAttr.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

def Access : I32BitEnum<"Access", "access", [
    I32BitEnumCaseNone<"None", "none">,
    I32BitEnumCaseBit<"Read", 0, "read">,
    I32BitEnumCaseBit<"Write", 1, "write">
  ]> {
  let separator = " ";
  let printBitEnumQuoted = 0;
  let cppNamespace = "::test";
}
def AccessAttr : EnumAttr<Test_Dialect, Access, "access">;

// CHECK-LABEL: AccessList::parse(
// CHECK: if (parser.parseOptionalKeyword(&attrStr, {"none","read","write"})) break;
// CHECK-LABEL: AccessList::print(
// CHECK: stringifyAccess(caseValue)
def AccessList : TEST_Op<"access_list"> {
  let arguments = (ins AccessAttr:$flags);
  let assemblyFormat = "enum($flags) attr-dict";
}

// CHECK-LABEL: CustomDict::parse(
// CHECK: parseDict(parser, result.attributes)
// CHECK-LABEL: CustomDict::print(
// CHECK: printDict(_odsPrinter, *this, getInstruction()->getAttrDictionary())
// CHECK: _odsPrinter << getInput().getType()
def CustomDict : TEST_Op<"custom_dict"> {
  let arguments = (ins AnyValue:$input);
  let assemblyFormat = [{
    $input custom<Dict>(attr-dict) `:` qualified(type($input))
  }];
}

// CHECK-LABEL: void ExplicitAttributes::_odsPrintPropertiesAsKeyValueList(
// CHECK: _odsPrinter.printSymbolName(getSymNameAttr().getValue())
// CHECK: printKey("tag", /*printValue=*/false)
// CHECK: auto caseValue = getSizeAttr().getValue()
// CHECK: stringifySize(caseValue)
def ExplicitAttributes : TEST_Op<"explicit_attributes"> {
  let arguments = (ins BIR_SymbolNameAttr:$sym_name, BIR_UnitAttr:$tag,
                       I32EnumAttr<"Size", "size", [
                         I32EnumAttrCase<"Small", 0, "small">,
                         I32EnumAttrCase<"Large", 1, "large">
                       ]>:$size);
  let assemblyFormat = "prop-dict attr-dict";
}

// CHECK-LABEL: VariadicGroups::print(
// CHECK: _odsPrinter.printFunctionalType(getValues().join().getTypes(),
def VariadicGroups : TEST_Op<"variadic_groups"> {
  let arguments = (ins VariadicOfVariadic<AnyValue, "sizes">:$values,
                       BIR_DenseI32ArrayAttr:$sizes);
  let assemblyFormat = [{
    $values `:` functional-type($values, results) attr-dict
  }];
}
