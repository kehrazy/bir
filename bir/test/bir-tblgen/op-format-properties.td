// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def TestDialect : Dialect {
  let name = "test";
}

// CHECK-LABEL: void CustomProperties::print(
// CHECK: elidedProps.push_back("first")
// CHECK: printProperties(getContext(), _odsPrinter, getProperties(), elidedProps)
// CHECK-NOT: CustomProperties::_odsPrintPropertiesAsKeyValueList
def CustomProperties : Op<TestDialect, "custom_properties"> {
  let arguments = (ins BIR_AttrProp:$first, BIR_AttrProp:$second);
  let assemblyFormat = "$first prop-dict attr-dict";
  let hasCustomPropertiesPrinter = 1;
  let extraClassDeclaration = [{
    static void printProperties(::bir::BIRContext *, ::bir::OpAsmPrinter &,
                                const Properties &,
                                ::llvm::ArrayRef<::llvm::StringRef>);
  }];
}

// CHECK-LABEL: OptionalProperties::parse(
// CHECK: bool isUnitKey = key == "enabled" || key == "tag"
// CHECK-NEXT: if (!isUnitKey && parser.parseEqual())
// CHECK: if (succeeded(parser.parseOptionalEqual()))
// CHECK: prop.enabled = true;
// CHECK: if (succeeded(parser.parseOptionalEqual()))
// CHECK-LABEL: void OptionalProperties::print(
// CHECK: if (getLabel() == std::nullopt)
// CHECK: elidedProps.push_back("label")
// CHECK: if (getCount() == 1)
// CHECK: elidedProps.push_back("count")
// CHECK: if (getEnabled() == false)
// CHECK: elidedProps.push_back("enabled")
// CHECK-LABEL: void OptionalProperties::_odsPrintPropertiesAsKeyValueList
// CHECK: printKey("label", /*printValue=*/true)
// CHECK: printKey("count", /*printValue=*/true)
// CHECK: printKey("enabled", /*printValue=*/false)
// CHECK: printKey("tag", /*printValue=*/false)
def OptionalProperties : Op<TestDialect, "optional_properties"> {
  let arguments = (ins OptionalProp<StringProp>:$label,
                       DefaultValuedProp<I32Prop, "1">:$count,
                       UnitProp:$enabled, BIR_UnitAttr:$tag);
  let assemblyFormat = "prop-dict attr-dict";
}

// CHECK-LABEL: OptionalUnitProperty::parse(
// CHECK: parser.parseOptionalKeyword("is_optional")
// CHECK: result.getOrAddProperties<OptionalUnitProperty::Properties>().is_optional = true
// CHECK-LABEL: void OptionalUnitProperty::print(
// CHECK: _odsPrinter << " is_optional"
def OptionalUnitProperty : Op<TestDialect, "optional_unit_property"> {
  let arguments = (ins UnitProp:$is_optional);
  let assemblyFormat = "(`is_optional` $is_optional^)? attr-dict";
}

// CHECK-LABEL: OptionalUnitPropertyNoElide::parse(
// CHECK: parser.parseOptionalKeyword(&keyword,
// CHECK-NEXT: {"unit", "unit_absent"}
// CHECK: propStorage = (keyword == "unit")
// CHECK: if (is_optionalPropParseResult.has_value() && failed(*is_optionalPropParseResult))
def OptionalUnitPropertyNoElide : Op<TestDialect, "optional_unit_property_no_elide"> {
  let arguments = (ins UnitProp:$is_optional);
  let assemblyFormat = "($is_optional^)? attr-dict";
}

// CHECK-LABEL: UnorderedProperties::parse(
// CHECK: parser.parseOptionalKeyword("enabled")
// CHECK: result.getOrAddProperties<UnorderedProperties::Properties>().enabled = true
// CHECK: parser.parseOptionalKeyword("quiet")
// CHECK: result.getOrAddProperties<UnorderedProperties::Properties>().quiet = true
// CHECK-LABEL: void UnorderedProperties::print(
// CHECK: _odsPrinter << " enabled"
// CHECK: _odsPrinter << " quiet"
def UnorderedProperties : Op<TestDialect, "unordered_properties"> {
  let arguments = (ins UnitProp:$enabled, UnitProp:$quiet);
  let assemblyFormat = "oilist(`enabled` $enabled | `quiet` $quiet) attr-dict";
}
