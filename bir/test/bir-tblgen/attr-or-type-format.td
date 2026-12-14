// RUN: bir-tblgen -gen-attrdef-defs %s | FileCheck %s --check-prefix=ATTR
// RUN: bir-tblgen -gen-typedef-defs %s | FileCheck %s --check-prefix=TYPE

include "mlir/IR/AttrTypeBase.td"
include "bir/IR/OpBase.td"
include "mlir/IR/EnumAttr.td"

def Test_Dialect : Dialect {
  let name = "TestDialect";
  let cppNamespace = "::test";
}

class TestAttr<string name> : AttrDef<Test_Dialect, name>;
class TestType<string name> : TypeDef<Test_Dialect, name>;

def AttrParamA : AttrParameter<"TestParamA", "an attribute param A"> {
  let parser = "::parseAttrParamA($_parser, $_type)";
  let printer = "::printAttrParamA($_printer, $_self)";
}

def AttrParamB : AttrParameter<"TestParamB", "an attribute param B"> {
  let parser = "$_type ? ::parseAttrWithType($_parser, $_type) : ::parseAttrWithout($_parser)";
  let printer = "::printAttrB($_printer, $_self)";
}

def TypeParamA : TypeParameter<"TestParamC", "a type param C"> {
  let parser = "::parseTypeParamC($_parser)";
  let printer = "$_printer << $_self";
}

def TypeParamB : TypeParameter<"TestParamD", "a type param D"> {
  let parser = "someFcnCall()";
  let printer = "myPrinter($_self)";
}

def AttrA : TestAttr<"TestA"> {
  let parameters = (ins
      "IntegerAttr":$value,
      AttrParamA:$complex
  );

  let mnemonic = "attr_a";
  let assemblyFormat = "`hello` `=` $value `,` $complex `)`";
}

def AttrB : TestAttr<"TestB"> {
  let parameters = (ins
      AttrParamA:$v0,
      AttrParamB:$v1
  );

  let mnemonic = "attr_b";
  let assemblyFormat = "`{` struct($v0, $v1) `}`";
}

def AttrC : TestAttr<"TestF"> {
  let parameters = (ins "int":$v0, "int":$v1);

  let mnemonic = "attr_c";
  let assemblyFormat = "params";
}

def TestSelfType : AttributeSelfTypeParameter<"", "::bir::Type",
    "::bir::NoneType::get($_ctxt)">;

def AttrD : TestAttr<"TestG"> {
  let parameters = (ins "int":$a, TestSelfType:$type);
  let mnemonic = "attr_d";
  let assemblyFormat = "$a";
}

def AttrE : TestAttr<"TestH"> {
  let parameters = (ins TestSelfType:$type);
  let mnemonic = "attr_e";
  let assemblyFormat = "custom<UseType>(ref($type))";
}

def TestEnum : I32EnumAttr<"TestEnum", "TestEnumType", [
  I32EnumAttrCase<"first", 0>,
  I32EnumAttrCase<"second", 1>,
]> {
  let genSpecializedAttr = 0;
}

def EnumAttrA : EnumAttr<Test_Dialect, TestEnum, "EnumAttrA"> {
  let assemblyFormat = "custom<Foo>($value)";
}

def TestEnumB : I32EnumAttr<"TestEnumB", "TestEnumType", [
  I32EnumAttrCase<"Plus", 0, "+">,
  I32EnumAttrCase<"LongString", 1, "dash-separated-sentence">,
  I32EnumAttrCase<"Other", 2>
]> {
  let genSpecializedAttr = 0;
}

def EnumAttrB : EnumAttr<Test_Dialect, TestEnumB, "EnumAttrB"> {
  let assemblyFormat = "$value";
}

def TestStructEnum : I32EnumAttr<"TestStructEnum", "TestStructEnumType", [
  I32EnumAttrCase<"first", 0>,
  I32EnumAttrCase<"second", 1>,
]> {
  let genSpecializedAttr = 0;
}

def EnumAttrC : EnumAttr<Test_Dialect, TestStructEnum, "EnumAttrC">;

def AttrWithEnumAttrStruct : TestAttr<"AttrWithEnumAttrStruct"> {
  let parameters = (ins
    EnumAttrParameter<EnumAttrC>:$required,
    OptionalEnumAttrParameter<EnumAttrC>:$optional
  );
  let mnemonic = "enum_attr_struct";
  let assemblyFormat = "`<` struct(params) `>`";
}

def TestStructBitEnum : I32BitEnum<"TestStructBitEnum", "", [
  I32BitEnumCaseNone<"none">,
  I32BitEnumCaseBit<"read", 0>,
  I32BitEnumCaseBit<"write", 1>,
]> {
  let separator = ", ";
}

def EnumAttrD : EnumAttr<Test_Dialect, TestStructBitEnum, "EnumAttrD">;

def AttrWithBitEnumAttrStruct : TestAttr<"AttrWithBitEnumAttrStruct"> {
  let parameters = (ins
    EnumAttrParameter<EnumAttrD>:$flags,
    "int64_t":$count
  );
  let mnemonic = "bit_enum_attr_struct";
  let assemblyFormat = "`<` struct(params) `>`";
}

// TYPE-LABEL: TestCType::parse(
// TYPE: odsParser.parseKeyword("foo")
// TYPE: ::parseTypeParamC(odsParser)
// TYPE: odsPrinter << "foo"
def TypeA : TestType<"TestC"> {
  let parameters = (ins
      "IntegerAttr":$value,
      TypeParamA:$complex
  );

  let mnemonic = "type_c";
  let assemblyFormat = "`foo` `,` `:` `bob` `bar` $value struct($complex) `)`";
}

// TYPE-LABEL: TestDType::parse(
// TYPE: _paramKey == "v1"
// TYPE: _paramKey == "v2"
// TYPE: myPrinter(getV1())
def TypeB : TestType<"TestD"> {
  let parameters = (ins
      TypeParamA:$v0,
      TypeParamB:$v1,
      TypeParamA:$v2,
      TypeParamB:$v3
  );

  let mnemonic = "type_d";
  let assemblyFormat = "`<` `foo` `:` $v0 `,` struct($v1, $v2) `,` $v3 `>`";
}

// TYPE-LABEL: TestEType::parse(
// TYPE: _paramKey == "v0"
// TYPE: _paramKey == "v2"
// TYPE: _paramKey == "v1"
// TYPE: _paramKey == "v3"
def TypeC : TestType<"TestE"> {
  let parameters = (ins
      "IntegerAttr":$v0,
      "IntegerAttr":$v1,
      "IntegerAttr":$v2,
      "IntegerAttr":$v3
  );

  let mnemonic = "type_e";
  let assemblyFormat = "`{` struct($v0, $v2) `}` `{` struct($v1, $v3) `}`";
}

// TYPE-LABEL: TestFType::parse(
// TYPE: _result_a.value_or(int())
def TypeD : TestType<"TestF"> {
  let parameters = (ins OptionalParameter<"int">:$a);
  let mnemonic = "type_f";
  let assemblyFormat = "$a";
}

// TYPE-LABEL: TestGType::parse(
// TYPE: if (odsParser.parseComma())
// TYPE: if (!(getA() == int()))
// TYPE: odsPrinter.printStrippedAttrOrType(getB())
def TypeE : TestType<"TestG"> {
  let parameters = (ins OptionalParameter<"int">:$a, "int":$b);
  let mnemonic = "type_g";
  let assemblyFormat = "params";
}

// TYPE-LABEL: TestHType::parse(
// TYPE: if (!_seen_b)
// TYPE: if (!(getA() == int()))
def TypeF : TestType<"TestH"> {
  let parameters = (ins OptionalParameter<"int">:$a, "int":$b);
  let mnemonic = "type_h";
  let assemblyFormat = "struct(params)";
}

// TYPE-LABEL: TestIType::parse(
// TYPE: if (odsParser.parseOptionalComma()) break;
// TYPE: _result_b =
def TypeG : TestType<"TestI"> {
  let parameters = (ins "int":$a, OptionalParameter<"int">:$b);
  let mnemonic = "type_i";
  let assemblyFormat = "params";
}

// TYPE-LABEL: TestJType::parse(
// TYPE: odsParser.parseOptionalLParen()
// TYPE: odsParser.parseKeyword("x")
// TYPE: odsParser.parseRParen()
def TypeH : TestType<"TestJ"> {
  let parameters = (ins "int":$a, OptionalParameter<"int">:$b);
  let mnemonic = "type_j";
  let assemblyFormat = "(`(` $b^ `)`) : (`x`)? $a";
}

// TYPE-LABEL: TestKType::parse(
// TYPE: _result_a.value_or(10)
// TYPE: if (!(getA() == 10))
def TypeI : TestType<"TestK"> {
  let parameters = (ins DefaultValuedParameter<"int", "10">:$a);
  let mnemonic = "type_k";
  let assemblyFormat = "$a";
}

// TYPE-LABEL: TestLType::parse(
// TYPE: parseB(odsParser
// TYPE: *_result_a
// TYPE: printB(odsPrinter
def TypeJ : TestType<"TestL"> {
  let parameters = (ins "int":$a, OptionalParameter<"Attribute">:$b);
  let mnemonic = "type_j";
  let assemblyFormat = "custom<A>($a) custom<B>($b, ref($a))";
}

def ConvertFromStorageParameter : TypeParameter<"int", ""> {
  let cppStorageType = "float";
  let convertFromStorage = "static_cast<int>($_self)";
}

// TYPE-LABEL: TestMType::parse(
// TYPE: static_cast<int>(
def TypeK : TestType<"TestM"> {
  let parameters = (ins ConvertFromStorageParameter:$a);
  let mnemonic = "type_k";
  let assemblyFormat = "$a";
}

// TYPE-LABEL: TestNType::parse(
// TYPE: parseFoo(odsParser,
// TYPE: printFoo(odsPrinter
def TypeL : TestType<"TestN"> {
  let parameters = (ins "int":$a);
  let mnemonic = "type_l";
  let assemblyFormat = [{ custom<Foo>($a, "1") }];
}

// TYPE-LABEL: TestOType::parse(
// TYPE: odsParser.parseOptionalQuestion()
// TYPE: odsPrinter << "?"
def TypeM : TestType<"TestO"> {
  let parameters = (ins OptionalParameter<"int">:$a);
  let mnemonic = "type_m";
  let assemblyFormat = "(`?`) : ($a^)?";
}

// TYPE-LABEL: TestPType::parse(
// TYPE: odsParser.parseOptionalQuestion()
// TYPE: _paramKey == "a"
// TYPE: _paramKey == "b"
def TypeN : TestType<"TestP"> {
  let parameters = (ins OptionalParameter<"int">:$a,
                        OptionalParameter<"int">:$b);
  let mnemonic = "type_n";
  let assemblyFormat = "`<` (`?`) : (struct($a, $b)^)? `>`";
}

// TYPE-LABEL: TestQType::parse(
// TYPE: parseAB(odsParser
// TYPE: !odsCustomResult.has_value()
// TYPE: result.has_value() && ::bir::failed(*result)
def TypeO : TestType<"TestQ"> {
  let parameters = (ins OptionalParameter<"int">:$a);
  let mnemonic = "type_o";
  let assemblyFormat = "(custom<AB>($a)^ `x`) : (`y`)?";
}

// TYPE-LABEL: TestSType::parse(
// TYPE: ::bir::FieldParser<::bir::ArrayAttr>
def TypeS : TestType<"TestS"> {
  let parameters = (ins "::bir::ArrayAttr":$a);
  let mnemonic = "type_s";
  let genVerifyDecl = 1;
  let assemblyFormat = "$a";
}

def AttrT : TestAttr<"TestT"> {
  let parameters = (ins
      AttrParamA:$v0,
      AttrParamB:$v1,
      OptionalParameter<"AttrParamB">:$v2
  );

  let mnemonic = "attr_t";
  let assemblyFormat = "`{` struct($v0, custom<NestedCustom>($v1), $v2) `}`";
}

def AttrWithArrayRefInStruct : TestAttr<"AttrWithArrayRefInStruct"> {
  let parameters = (ins
    ArrayRefParameter<"int64_t">:$elements,
    "int64_t":$count
  );
  let mnemonic = "arr_struct";
  let assemblyFormat = "`<` struct(params) `>`";
}

def AttrWithArrayRefInStructLast : TestAttr<"AttrWithArrayRefInStructLast"> {
  let parameters = (ins
    "int64_t":$count,
    ArrayRefParameter<"int64_t">:$elements
  );
  let mnemonic = "arr_struct_last";
  let assemblyFormat = "`<` struct(params) `>`";
}

def AttrWithOptArrayRefInStruct : TestAttr<"AttrWithOptArrayRefInStruct"> {
  let parameters = (ins
    OptionalArrayRefParameter<"int64_t">:$elements,
    "int64_t":$count
  );
  let mnemonic = "opt_arr_struct";
  let assemblyFormat = "`<` struct(params) `>`";
}

// ATTR-LABEL: TestAAttr::parse(
// ATTR: _result_value = ::bir::FieldParser<IntegerAttr>
// ATTR: ::parseAttrParamA(odsParser, odsType)
// ATTR: ::printAttrParamA(odsPrinter, getComplex())

// ATTR-LABEL: TestBAttr::parse(
// ATTR: _paramKey == "v0"
// ATTR: _paramKey == "v1"
// ATTR: ::parseAttrWithType(odsParser, odsType)
// ATTR: ::printAttrB(odsPrinter, getV1())

// ATTR-LABEL: TestFAttr::parse(
// ATTR: _result_v0 =
// ATTR: odsParser.parseComma()
// ATTR: _result_v1 =

// ATTR-LABEL: TestGAttr::parse(
// ATTR: ::llvm::dyn_cast<::bir::Type>(odsType)
// ATTR: _result_type.value_or(::bir::NoneType::get(

// ATTR-LABEL: TestHAttr::parse(
// ATTR: _result_type.value_or(::bir::NoneType::get(

// ATTR-LABEL: TestTAttr::parse(
// ATTR: parseNestedCustom(odsParser
// ATTR: ::bir::detail::unwrapForCustomParse(_result_v1)
// ATTR: printNestedCustom(odsPrinter

// ATTR-LABEL: AttrWithArrayRefInStructAttr::parse(
// ATTR: odsParser.parseLSquare()
// ATTR: FieldParser<::llvm::SmallVector<int64_t>>
// ATTR: odsParser.parseRSquare()
// ATTR: _paramKey == "count"

// ATTR-LABEL: AttrWithArrayRefInStructLastAttr::parse(
// ATTR: _paramKey == "count"
// ATTR: _paramKey == "elements"
// ATTR-NOT: odsParser.parseLSquare()
// ATTR: FieldParser<::llvm::SmallVector<int64_t>>

// ATTR-LABEL: AttrWithBitEnumAttrStructAttr::parse(
// ATTR: odsParser.parseLSquare()
// ATTR: FieldParser<::TestStructBitEnum>::parse(odsParser)
// ATTR: odsParser.parseRSquare()

// ATTR-LABEL: AttrWithEnumAttrStructAttr::parse(
// ATTR: ::bir::FieldParser<::TestStructEnum>::parse(odsParser)
// ATTR: odsPrinter << getRequired().getValue()
// ATTR: odsPrinter << getOptional().getValue()

// ATTR-LABEL: AttrWithOptArrayRefInStructAttr::parse(
// ATTR: _paramKey == "elements"
// ATTR: _paramKey == "count"
// ATTR: odsPrinter << "elements = "

// ATTR-LABEL: TestEnumAttr::parse(
// ATTR: parseFoo(odsParser
// ATTR: printFoo(odsPrinter

// ATTR-LABEL: TestEnumBAttr::parse(
// ATTR: parseKeywordOrString
