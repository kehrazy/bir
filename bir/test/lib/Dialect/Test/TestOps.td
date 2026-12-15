//===- TestOps.td - Test operations ------------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/IR/OpBase.td"
include "bir/IR/OpAsmInterface.td"
include "bir/Interfaces/DataFlowInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"
include "mlir/IR/EnumAttr.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// Exercise data flow without using any of the built-in storage operations.
def ReadSlotOp : TEST_Op<"read_slot", [
    DefaultFallThrough, LoadOpInterface, SameOperandsAndResultType]> {
  let arguments = (ins Arg<AnyValue, "slot", [MemRead]>:$source);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "`(` $source `)` attr-dict";
}

def WriteSlotOp : TEST_Op<"write_slot", [
    DefaultFallThrough, StoreOpInterface, SameTypeOperands]> {
  let arguments = (ins Arg<AnyValue, "slot", [MemWrite]>:$destination,
                       AnyValue:$source);
  let assemblyFormat = "$destination `,` $source attr-dict";
}

def StagedEffectsOp : TEST_Op<"staged_effects", [
    DefaultFallThrough,
    MemoryEffects<[MemReadAt<1>, MemWriteAt<0>, MemReadAt<0>]>]> {
  let assemblyFormat = "attr-dict";
}

def UnknownTransferOp : TEST_Op<"unknown_transfer", [NoMemoryEffect]> {
  let assemblyFormat = "attr-dict";
}

def RegionsOp : TEST_Op<"regions"> {
  let regions = (region AnyRegion:$body);
  let assemblyFormat = "$body attr-dict";
}

def FormatTypesOp : TEST_Op<"format_types"> {
  let arguments = (ins AnyValue:$input);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `to` qualified(type($result))";
}

def FormatFunctionalTypeOp : TEST_Op<"format_functional_type"> {
  let arguments = (ins Variadic<AnyValue>:$inputs);
  let results = (outs Variadic<AnyValue>:$outputs);
  let assemblyFormat = [{
    `(` operands `)` attr-dict `:` functional-type(operands, results)
  }];
}

def FormatVariadicOp : TEST_Op<"format_variadic"> {
  let arguments = (ins Variadic<AnyValue>:$inputs);
  let results = (outs Variadic<AnyValue>:$outputs);
  let assemblyFormat = [{
    `(` $inputs `)` (`:` `(` type($inputs)^ `)`)?
    (`->` `(` type($outputs)^ `)`)? attr-dict
  }];
}

def FormatOptionalResultOp : TEST_Op<"format_optional_result"> {
  let results = (outs Optional<AnyValue>:$output);
  let assemblyFormat = "(`->` type($output)^)? attr-dict";
}

def Test_Width : TypeDef<Test_Dialect, "Width"> {
  let summary = "a test width";
  let mnemonic = "width";
  let genVerifyDecl = 1;
  let parameters = (ins "unsigned":$width);
  let assemblyFormat = "`<` params `>`";
}

def Test_Layout : AttrDef<Test_Dialect, "Layout", [
    PredAttrTrait<"alignment is a power of two",
                  CPred<"::llvm::isPowerOf2_32($alignment)">>]> {
  let summary = "a test layout";
  let mnemonic = "layout";
  let parameters = (ins StringRefParameter<>:$name, "int64_t":$offset,
                        DefaultValuedParameter<"unsigned", "1">:$alignment);
  let assemblyFormat = "`<` struct(params) `>`";
}

def FormatQualifiedOp : TEST_Op<"format_qualified"> {
  let arguments = (ins Test_Layout:$first, Test_Layout:$second);
  let results = (outs Test_Width:$plain, Test_Width:$full);
  let assemblyFormat = [{
    $first `,` qualified($second) attr-dict `->`
    type($plain) `,` qualified(type($full))
  }];
}

def OIListOp : TEST_Op<"oilist"> {
  let arguments = (ins BIR_UnitAttr:$fast, BIR_UnitAttr:$exact,
                       OptionalAttr<BIR_StringAttr>:$label);
  let assemblyFormat = [{
    oilist<`,`>(`fast` $fast | `exact` $exact | `label` `=` $label)
    attr-dict-with-keyword
  }];
}

def FormatOptionalOp : TEST_Op<"format_optional"> {
  let arguments = (ins BIR_UnitAttr:$enabled, OptionalAttr<BIR_StringAttr>:$label);
  let assemblyFormat = [{
    (`enabled` $enabled^) : (`disabled`)? (`label` $label^)? attr-dict
  }];
}

def FormatDefaultOp : TEST_Op<"format_default"> {
  let arguments = (ins DefaultValuedStrAttr<BIR_StringAttr, "none">:$mode);
  let assemblyFormat = "(`mode` $mode^)? attr-dict";
}

def FormatCustomDirectiveAttributes : TEST_Op<"format_custom_attributes"> {
  let arguments = (ins BIR_IntegerAttr:$attr, OptionalAttr<BIR_IntegerAttr>:$optAttr);
  let assemblyFormat = "custom<CustomDirectiveAttributes>($attr, $optAttr) attr-dict";
}

def FormatCustomDirectiveWithOptionalOperandRef
    : TEST_Op<"format_custom_operand_ref"> {
  let arguments = (ins Optional<AnyBits>:$optOperand);
  let assemblyFormat = [{
    (`(` $optOperand^ `)`)? `:`
    custom<CustomDirectiveOptionalOperandRef>(ref($optOperand))
    attr-dict
  }];
}

def FormatOptionalCustomParser : TEST_Op<"format_optional_custom"> {
  let arguments = (ins OptionalAttr<BIR_IntegerAttr>:$attr);
  let assemblyFormat = "attr-dict (custom<OptionalCustomParser>($attr)^) : (`bar`)?";
}

def TestTypeCustom : TypeDef<Test_Dialect, "TestTypeCustom"> {
  let parameters = (ins "int":$a, OptionalParameter<"std::optional<int>">:$b);
  let mnemonic = "custom_type";
  let assemblyFormat = [{ `<` custom<CustomTypeA>($a) ``
                              custom<CustomTypeB>(ref($a), $b) `>` }];
}

def FormatPropertiesOp : TEST_Op<"format_properties"> {
  let arguments = (ins BIR_AttrProp:$value, BIR_AttrProp:$other,
                       BIR_StringAttr:$name, BIR_UnitAttr:$enabled);
  let assemblyFormat = "$value prop-dict attr-dict-with-keyword";
}

def CustomPropertiesPrinterOp : TEST_Op<"custom_properties_printer"> {
  let arguments = (ins BIR_AttrProp:$first, BIR_AttrProp:$second,
                       BIR_AttrProp:$third);
  let assemblyFormat = "$first prop-dict attr-dict";
  let hasCustomPropertiesPrinter = 1;
  let extraClassDeclaration = [{
    static void printProperties(::bir::BIRContext *, ::bir::OpAsmPrinter &,
                                const Properties &,
                                ::llvm::ArrayRef<::llvm::StringRef>);
  }];
}

def FormatRegionsOp : TEST_Op<"format_regions"> {
  let regions = (region VariadicRegion<AnyRegion>:$bodies);
  let assemblyFormat = "`(` regions `)` attr-dict";
}

def FormatNamedRegionsOp : TEST_Op<"format_named_regions"> {
  let regions = (region AnyRegion:$body, VariadicRegion<AnyRegion>:$others);
  let assemblyFormat = "$body (`else` $others^)? attr-dict-with-keyword";
}

def FormatBranchOp : TEST_Op<"br", [Terminator]> {
  let successors = (successor AnySuccessor:$dest);
  let assemblyFormat = "$dest attr-dict";
}

def FormatSwitchOp : TEST_Op<"switch", [Terminator]> {
  let successors = (successor VariadicSuccessor<AnySuccessor>:$targets);
  let assemblyFormat = "`[` successors `]` attr-dict";
}

def FormatBranchesOp : TEST_Op<"branches", [Terminator]> {
  let successors = (successor AnySuccessor:$dest,
                              VariadicSuccessor<AnySuccessor>:$others);
  let assemblyFormat = "$dest `[` $others `]` attr-dict";
}

def FormatSymbolOp : TEST_Op<"format_symbol"> {
  let arguments = (ins BIR_SymbolNameAttr:$sym_name,
                       OptionalAttr<BIR_SymbolNameAttr>:$alias);
  let assemblyFormat = "$sym_name (`as` $alias^)? attr-dict";
}

def WrappingRegionOp : TEST_Op<"wrapping_region"> {
  let summary = "Exercise generic operation parsing inside a custom parser";
  let regions = (region AnyRegion:$body);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def FormatVariadicOperandsOp : TEST_Op<"format_variadic_operands",
    [SameVariadicOperandSize, SameVariadicResultSize]> {
  let arguments = (ins Variadic<AnyValue>:$lhs, AnyValue:$middle,
                       Variadic<AnyValue>:$rhs);
  let results = (outs Variadic<AnyValue>:$left, Variadic<AnyValue>:$right);
  let assemblyFormat = [{
    `(` $lhs `)` $middle `(` $rhs `)` attr-dict `:` functional-type(operands, results)
  }];
}

def FormatSegmentsOp : TEST_Op<"format_segments",
    [AttrSizedOperandSegments, AttrSizedResultSegments]> {
  let arguments = (ins Variadic<AnyValue>:$lhs, AnyValue:$middle,
                       Variadic<AnyValue>:$rhs);
  let results = (outs Variadic<AnyValue>:$left, Variadic<AnyValue>:$right);
  let assemblyFormat = [{
    `(` $lhs `)` $middle `(` $rhs `)` attr-dict `:` `(` type(operands) `)`
    `->` (`left` `(` type($left)^ `)`)? (`right` `(` type($right)^ `)`)?
  }];
}

def FormatExplicitSegmentsOp : TEST_Op<"format_explicit_segments",
    [AttrSizedOperandSegments, AttrSizedResultSegments]> {
  let arguments = (ins Variadic<AnyValue>:$lhs, Variadic<AnyValue>:$rhs);
  let results = (outs Variadic<AnyValue>:$left, Variadic<AnyValue>:$right);
  let assemblyFormat = [{
    `(` operands `)` prop-dict attr-dict `:` functional-type(operands, results)
  }];
}

def FormatVariadicOfVariadicOperand : TEST_Op<"format_variadic_of_variadic_operand"> {
  let arguments = (ins VariadicOfVariadic<AnyValue, "operand_segments">:$operand,
                       BIR_DenseI32ArrayAttr:$operand_segments);
  let assemblyFormat = [{ $operand `:` type($operand) attr-dict }];
}

def FormatTerminatorOp : TEST_Op<"end", [Terminator]> {
  let assemblyFormat = "attr-dict";
}

def FormatSingleBlockOp : TEST_Op<"single_block", [
    SingleBlockImplicitTerminator<"FormatTerminatorOp">]> {
  let regions = (region AnyRegion:$body);
  let assemblyFormat = "$body attr-dict";
}

def TestEnumCase0 : I32EnumCase<"Case0", 0>;
def TestEnumCase1 : I32EnumCase<"Case1", 1>;

def TestEnum : I32Enum<"TestEnum", "a test enum", [TestEnumCase0, TestEnumCase1]> {
  let cppNamespace = "::test";
}

def TestEnumAttr : EnumAttr<Test_Dialect, TestEnum, "enum">;

def FormatEnumOp : TEST_Op<"format_enum"> {
  let arguments = (ins TestEnumAttr:$value);
  let assemblyFormat = "enum($value) attr-dict";
}

def TestNonKeywordEnumCase : I32EnumCase<"NonKeyword", 0, "non-keyword">;
def TestNonKeywordEnum
    : I32Enum<"TestNonKeywordEnum", "a non-keyword enum",
              [TestNonKeywordEnumCase]> {
  let cppNamespace = "::test";
}
def TestNonKeywordEnumAttr
    : EnumAttr<Test_Dialect, TestNonKeywordEnum, "non_keyword_enum">;

// Unquoted bit enums use a separator-aware attribute parser instead of the
// operation-level enum parser, which only accepts one keyword or string.

def TestBitEnumNone : I32BitEnumCaseNone<"None">;
def TestBitEnumBit0 : I32BitEnumCaseBit<"Bit0", 0>;
def TestBitEnumBit1 : I32BitEnumCaseBit<"Bit1", 1>;

def TestBitEnum : I32BitEnum<"TestBitEnum", "a test bit enum",
                             [TestBitEnumNone, TestBitEnumBit0,
                              TestBitEnumBit1]> {
  let cppNamespace = "::test";
  let printBitEnumQuoted = 0;
}

def TestBitEnumAttr : EnumAttr<Test_Dialect, TestBitEnum, "bit_enum">;

def FormatNonKeywordEnumOp : TEST_Op<"format_non_keyword_enum"> {
  let arguments = (ins TestNonKeywordEnumAttr:$value);
  let assemblyFormat = "enum($value) attr-dict";
}

def FormatBitEnumOp : TEST_Op<"format_bit_enum"> {
  let arguments = (ins TestBitEnumAttr:$value);
  let assemblyFormat = "$value attr-dict";
}

def ParseB64BytesOp : TEST_Op<"parse_b64"> {
  let arguments = (ins BIR_StringAttr:$b64);
  let hasCustomAssemblyFormat = 1;
}

def FormatDimensionListOp : TEST_Op<"format_dimension_list"> {
  let arguments = (ins BIR_DenseI64ArrayAttr:$dims);
  let assemblyFormat = "custom<DimensionList>($dims) attr-dict";
}

def TestBlobAttr : AttrDef<Test_Dialect, "Blob"> {
  let mnemonic = "blob";
  let parameters = (ins
    ResourceHandleParameter<"::test::TestDialectResourceBlobHandle">:$handle
  );
  let assemblyFormat = "`<` $handle `>`";
}

def TestAnyAttr : BIR_Attr<"::bir::Attribute", "any attribute">;

def TestAttrWithLoc : TEST_Op<"attr_with_loc"> {
  let summary = "op's attribute has a location";
  let arguments = (ins TestAnyAttr:$loc, TestAnyAttr:$value);
  let assemblyFormat = "`(` $value `` custom<OptionalLoc>($loc) `)` attr-dict";
}

def TestDecimalShapeAttr : AttrDef<Test_Dialect, "TestDecimalShape"> {
  let mnemonic = "decimal_shape";
  let parameters = (ins ArrayRefParameter<"int64_t">:$shape);
  let hasCustomAssemblyFormat = 1;
}

def TestCustomFloatAttr : AttrDef<Test_Dialect, "TestCustomFloat"> {
  let mnemonic = "custom_float";
  let parameters = (ins "::bir::StringAttr":$type_str, APFloatParameter<"">:$value);
  let assemblyFormat = [{
    `<` custom<CustomFloatAttr>($type_str, $value) `>`
  }];
}

def FormatFunctionalTypeSingleOp : TEST_Op<"format_functional_type_single"> {
  let arguments = (ins AnyValue:$source);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "$source attr-dict `:` functional-type($source, $result)";
}

def FormatAttributeListOp : TEST_Op<"format_attribute_list"> {
  let arguments = (ins BIR_SymbolRefAttr:$callee, BIR_TypeAttr:$signature,
                       OptionalAttr<BIR_ArrayAttr>:$params);
  let assemblyFormat = "$callee `:` $signature ($params^)? attr-dict";
}

// This is used to test the OpAsmOpInterface::getDefaultDialect() feature:
// operations nested in a region under this op will drop the "test." dialect
// prefix.
def DefaultDialectOp : TEST_Op<"default_dialect", [OpAsmOpInterface]> {
  let regions = (region AnyRegion:$body);
  let extraClassDeclaration = [{
    static ::llvm::StringRef getDefaultDialect() {
      return "test";
    }
  }];
  let assemblyFormat = "regions attr-dict-with-keyword";
}

// This is used to test the OpAsmOpInterface::getAsmBlockNames() feature:
// blocks nested in a region under this op will have a name defined by the
// interface.
def AsmBlockNameOp : TEST_Op<"block_names", [OpAsmOpInterface]> {
  let arguments = (ins DefaultValuedStrAttr<BIR_StringAttr, "foo">:$prefix);
  let regions = (region AnyRegion:$body);
  let extraClassDeclaration = [{
    void getAsmBlockNames(::bir::OpAsmSetBlockNameFn setNameFn) {
      std::string name;
      int count = 0;
      for (::bir::Block &block : getBody()) {
        name = getPrefix().str() + std::to_string(count++);
        setNameFn(&block, name);
      }
    }
  }];
  let assemblyFormat = "regions (`prefix` $prefix^)? attr-dict-with-keyword";
}

def FormatTypesMatchContextOp : TEST_Op<"format_types_match_context", [
    TypesMatchWith<"result has twice the input width", "value", "result",
        "::bir::IntegerType::get($_ctxt, 2 * " #
        "::llvm::cast<::bir::IntegerType>($_self).getWidth())">
  ]> {
  let arguments = (ins AnyBits:$value);
  let results = (outs AnyBits:$result);
  let assemblyFormat = "attr-dict $value `:` type($value)";
}

def FormatTypesMatchVarOp : TEST_Op<"format_types_match_var", [
    TypesMatchWith<"result type matches operand", "value", "result", "$_self">
  ]> {
  let arguments = (ins AnyValue:$value);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "attr-dict $value `:` type($value)";
}

def FormatTypesMatchVariadicOp : TEST_Op<"format_types_match_variadic", [
    RangedTypesMatchWith<"expected result types to match operand types",
                         "value", "result",
                         "llvm::make_range($_self.begin(), $_self.end())">
  ]> {
  let arguments = (ins Variadic<AnyValue>:$value);
  let results = (outs Variadic<AnyValue>:$result);
  let assemblyFormat = "`(` $value `)` attr-dict `:` `(` type($value) `)`";
}

def FormatTypesMatchAttrOp : TEST_Op<"format_types_match_attr", [
    TypesMatchWith<"result type matches constant", "value", "result", "$_self">
  ]> {
  let arguments = (ins BIR_IntegerAttr:$value);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "attr-dict $value";
}

def FormatTypesMatchOptionalOp : TEST_Op<"format_types_match_optional", [
    OptionalTypesMatchWith<"optional type matches result",
                           "result", "optional", "$_self">
  ]> {
  let arguments = (ins Optional<AnyValue>:$optional);
  let results = (outs Optional<AnyValue>:$result);
  let assemblyFormat = [{
    (`(` $optional^ `:` type($result) `)`)? attr-dict
  }];
}

def FormatCustomDirectiveRegions : TEST_Op<"format_custom_directive_regions"> {
  let regions = (region AnyRegion:$region, VariadicRegion<AnyRegion>:$other_regions);
  let assemblyFormat = [{
    custom<CustomDirectiveRegions>(
      $region, $other_regions
    )
    attr-dict
  }];
}

def FormatOptionalRegion : TEST_Op<"format_optional_region"> {
  let regions = (region AnyRegion:$body);
  let assemblyFormat = "($body^)? attr-dict-with-keyword";
}

def FormatVariadicRegion : TEST_Op<"format_variadic_region"> {
  let regions = (region VariadicRegion<AnyRegion>:$bodies);
  let assemblyFormat = "($bodies^ `found_regions`)? attr-dict-with-keyword";
}

def FormatCustomDirectiveResultsWithTypeRefs :
    TEST_Op<"format_type_refs",
              [AttrSizedResultSegments]> {
  let results = (outs AnyValue:$result, Optional<AnyValue>:$optResult,
                      Variadic<AnyValue>:$varResults);
  let assemblyFormat = [{
    custom<CustomDirectiveResults>(
      type($result), type($optResult), type($varResults)
    )
    custom<CustomDirectiveWithTypeRefs>(
      ref(type($result)), ref(type($optResult)), ref(type($varResults))
    )
    attr-dict
  }];
}

def FormatOperandListsOp : TEST_Op<"format_operand_lists",
    [AttrSizedOperandSegments]> {
  let arguments = (ins Variadic<AnyValue>:$args, Variadic<AnyValue>:$indices,
                       Variadic<AnyValue>:$params, Variadic<AnyValue>:$captures);
  let assemblyFormat = [{
    custom<OperandLists>($args, $indices, $params, $captures)
    attr-dict-with-keyword `:` functional-type(operands, results)
  }];
}

def FormatOptionalAttributesOp : TEST_Op<"format_optional_attributes"> {
  let arguments = (ins OptionalAttr<BIR_SymbolRefAttr>:$callee,
                       OptionalAttr<BIR_StringAttr>:$label,
                       OptionalAttr<BIR_ArrayAttr>:$params,
                       OptionalAttr<TestAnyAttr>:$value,
                       OptionalAttr<BIR_IntegerAttr>:$count);
  let assemblyFormat = [{
    `(` ($callee^)? `,` ($label^)? `,` ($params^)? `)`
    `(` ($value^)? `)` `(` ($count^)? `)` attr-dict
  }];
}

def TestAccessNone : I32BitEnumAttrCaseNone<"None", "none">;
def TestRead : I32BitEnumAttrCaseBit<"Read", 0, "read">;
def TestWrite : I32BitEnumAttrCaseBit<"Write", 1, "write">;
def TestReadWrite : I32BitEnumAttrCaseGroup<"ReadWrite", [TestRead, TestWrite],
                                             "rw">;
def TestAccess : I32BitEnumAttr<"Access", "access rights",
                                [TestAccessNone, TestRead, TestWrite,
                                 TestReadWrite]> {
  let cppNamespace = "::test";
  let printBitEnumPrimaryGroups = 1;
}

def FormatAccessOp : TEST_Op<"format_access"> {
  let arguments = (ins TestAccess:$access);
  let assemblyFormat = "attr-dict $access";
}

def TestWordSize : I32EnumAttr<"WordSize", "word size", [
    I32EnumAttrCase<"32Bit", 32, "word">,
    I32EnumAttrCase<"64Bit", 64, "double-word">
  ]> {
  let cppNamespace = "::test";
}

def FormatWordSizeOp : TEST_Op<"format_word_size"> {
  let arguments = (ins TestWordSize:$size);
  let assemblyFormat = "attr-dict $size";
}

def FormatPunctuationOp : TEST_Op<"format_punctuation"> {
  let arguments = (ins BIR_UnitAttr:$ellipsis, BIR_UnitAttr:$question,
                       BIR_UnitAttr:$star, BIR_UnitAttr:$plus,
                       BIR_UnitAttr:$minus, BIR_UnitAttr:$braces);
  let assemblyFormat = [{
    `{` `...` `?` `*` `+` `-` `}`
    (`...` $ellipsis^)? (`?` $question^)? (`*` $star^)?
    (`+` $plus^)? (`-` $minus^)? (`{` $braces^ `}`)?
    attr-dict-with-keyword
  }];
}

def TestAttrWithOptionalSigned : AttrDef<Test_Dialect, "TestAttrWithOptionalSigned"> {
  let parameters = (ins OptionalParameter<"std::optional<int64_t>">:$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_optional_signed";
}

def TestAttrWithOptionalUnsigned : AttrDef<Test_Dialect, "TestAttrWithOptionalUnsigned"> {
  let parameters = (ins OptionalParameter<"std::optional<uint64_t>">:$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_optional_unsigned";
}

def TestAttrWithInt8Params : AttrDef<Test_Dialect, "TestAttrWithInt8Params"> {
  let parameters = (ins "uint8_t":$unsigned8, "int8_t":$signed8);
  let assemblyFormat = "`<` $unsigned8 `,` $signed8 `>`";
  let mnemonic = "attr_with_int8_params";
}

// Test that plain `char` parameters print as bare keywords or quoted strings,
// not as integers (unlike uint8_t/int8_t which are widened numerically).
def TestAttrWithCharParam : AttrDef<Test_Dialect, "TestAttrWithCharParam"> {
  let parameters = (ins "char":$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_char_param";
}

def TestAttrWithOptionalChar : AttrDef<Test_Dialect, "TestAttrWithOptionalChar"> {
  let parameters = (ins OptionalParameter<"std::optional<char>">:$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_optional_char";
}

def TestAttrWithOptionalUInt8 : AttrDef<Test_Dialect, "TestAttrWithOptionalUInt8"> {
  let parameters = (ins OptionalParameter<"std::optional<uint8_t>">:$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_optional_uint8";
}

def TestAttrWithUInt8Array : AttrDef<Test_Dialect, "TestAttrWithUInt8Array"> {
  let parameters = (ins ArrayRefParameter<"uint8_t">:$values);
  let assemblyFormat = "`<` `[` $values `]` `>`";
  let mnemonic = "attr_with_uint8_array";
}

def TestAttrWithCharArray : AttrDef<Test_Dialect, "TestAttrWithCharArray"> {
  let parameters = (ins ArrayRefParameter<"char">:$values);
  let assemblyFormat = "`<` `[` $values `]` `>`";
  let mnemonic = "attr_with_char_array";
}

def TestAttrWithOptionalEnum : AttrDef<Test_Dialect, "TestAttrWithOptionalEnum"> {
  let parameters = (ins OptionalParameter<"std::optional<::test::WordSize>">:$value);
  let assemblyFormat = "`<` $value `>`";
  let mnemonic = "attr_with_optional_enum";
}

def ParseCustomOperationNameAPI : TEST_Op<"parse_custom_operation_name_api"> {
  let summary = "noop that exercises the parseCustomOperationName API";
  let arguments = (ins BIR_StringAttr:$name);
  let assemblyFormat = "`(` custom<CustomOperationNameEntry>($name) `)` attr-dict";
}

def TestSeverity : I32Enum<"Severity", "diagnostic severity", [
    I32EnumCase<"Error", 0, "error">, I32EnumCase<"Warning", 1, "warning">,
    I32EnumCase<"Remark", 2, "remark">, I32EnumCase<"Note", 3, "note">
  ]> {
  let cppNamespace = "::test";
}

def TestSeverityAttr : EnumAttr<Test_Dialect, TestSeverity, "severity">;

def DiagnosticOp : TEST_Op<"diagnostic"> {
  let arguments = (ins TestSeverityAttr:$severity, BIR_StringAttr:$message,
                       OptionalAttr<BIR_StringAttr>:$detail);
  let assemblyFormat = "enum($severity) $message (`with` $detail^)? attr-dict";
  let hasVerifier = 1;
}

def DeclarationOp : TEST_Op<"declaration"> {
  let summary = "Exercise named attributes added by a custom parser";
  let arguments = (ins BIR_SymbolNameAttr:$sym_name,
                       OptionalAttr<BIR_SymbolNameAttr>:$alias,
                       BIR_IntegerAttr:$value);
  let hasCustomAssemblyFormat = 1;
}

def CompleteOp : TEST_Op<"complete"> {
  let summary = "Report parser completions at the end of a source fragment";
  let arguments = (ins BIR_StringAttr:$source);
  let assemblyFormat = "$source attr-dict";
  let hasVerifier = 1;
}

def FormatOperandPairOp : TEST_Op<"format_operand_pair"> {
  let summary = "A pair of operands followed by an optional trailing list";
  let arguments = (ins AnyValue:$lhs, AnyValue:$rhs, Variadic<AnyValue>:$extra);
  let results = (outs Variadic<AnyValue>:$outputs);
  let hasCustomAssemblyFormat = 1;
}
