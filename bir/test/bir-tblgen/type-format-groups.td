// RUN: bir-tblgen -gen-typedef-defs %s | FileCheck %s

include "mlir/IR/AttrTypeBase.td"
include "bir/IR/OpBase.td"
def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TestType<string name, string fmt> : TypeDef<Test_Dialect, name> {
  let parameters = (ins OptionalParameter<"std::optional<int>">:$count);
  let mnemonic = !tolower(name);
  let assemblyFormat = fmt;
}

// CHECK-LABEL: CountType::parse(
// CHECK: _result_count = ::bir::FieldParser<std::optional<int>>::parse(odsParser)
// CHECK: if (!((::bir::succeeded(_result_count) && *_result_count)))
// CHECK: odsParser.parseKeyword("none")
// CHECK: odsParser.parseKeyword("items")
def OptionalParam : TestType<"Count",
    "`<` ($count^ `items`) : (`none`)? `>`">;

// CHECK-LABEL: ParamsType::print(
// CHECK: if (!(getCount() == std::optional<int>()))
// CHECK: odsPrinter << "("
// CHECK: odsPrinter << "none"
def OptionalParams : TestType<"Params",
    "`<` (`(` params^ `)` `items`) : (`none`)? `>`">;

// CHECK-LABEL: NamedType::print(
// CHECK: odsPrinter << "with"
// CHECK: if (!(getCount() == std::optional<int>()))
// CHECK: odsPrinter << ' ';
def OptionalStruct : TestType<"Named",
    "`<` (`with` struct(params)^ `items`) : (`none`)? `>`">;

// CHECK-LABEL: QualifiedType::print(
// CHECK: odsPrinter << "type";
// CHECK-NEXT: odsPrinter << "=";
// CHECK: odsPrinter << getInner();
// CHECK-NEXT: odsPrinter.printNewline();
// CHECK-NEXT: odsPrinter << " ";
def QualifiedType : TypeDef<Test_Dialect, "Qualified"> {
  let parameters = (ins "::bir::Type":$inner);
  let mnemonic = "qualified";
  let assemblyFormat = [{ `<` `type` `` `=` qualified($inner) `\n` ` ` `>` }];
}
