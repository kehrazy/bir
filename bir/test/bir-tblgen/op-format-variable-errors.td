// RUN: bir-tblgen -gen-op-defs -asmformat-error-is-fatal=false %s -o=%t 2>&1 | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// CHECK: error: attributes cannot be used as children to a `type` directive
def AttrType : TEST_Op<"attr_type"> {
  let arguments = (ins BIR_IntegerAttr:$attr);
  let assemblyFormat = "type($attr) attr-dict";
}

// CHECK: error: only literals, types, and variables can be used within an optional group
def DictInGroup : TEST_Op<"dict_in_group"> {
  let assemblyFormat = "(`with` prop-dict^)? attr-dict";
}

// CHECK: error: only variable length results can be used within an optional group
def FixedResult : TEST_Op<"fixed_result"> {
  let results = (outs AnyValue:$result);
  let assemblyFormat = "(`to` type($result)^)? attr-dict";
}

// CHECK: error: 'type' cannot be used as a child of another `type`
def NestedType : TEST_Op<"nested_type"> {
  let arguments = (ins AnyValue:$source);
  let assemblyFormat = "$source type(type($source)) attr-dict";
}

// CHECK: error: only optional attributes can be used in an oilist parsing group
def OIListAttr : TEST_Op<"oilist_attr"> {
  let arguments = (ins BIR_StringAttr:$name);
  let assemblyFormat = "oilist(`name` $name) attr-dict";
}

// CHECK: error: only variable length operands can be used within an oilist parsing group
def OIListOperand : TEST_Op<"oilist_operand"> {
  let arguments = (ins AnyValue:$value);
  let assemblyFormat = "oilist(`value` $value) attr-dict";
}

// CHECK: error: only default-valued or optional properties can be used in an oilist parsing group
def OIListProperty : TEST_Op<"oilist_property"> {
  let arguments = (ins BIR_AttrProp:$prop);
  let assemblyFormat = "oilist(`prop` $prop) attr-dict";
}

// CHECK: error: only variable length results can be used within an oilist parsing group
def OIListResult : TEST_Op<"oilist_result"> {
  let results = (outs AnyValue:$result);
  let assemblyFormat = "oilist(`to` type($result)) attr-dict";
}

// CHECK: error: only properties with default values that can be optionally parsed
def OptionalProperty : TEST_Op<"optional_property"> {
  let arguments = (ins BIR_AttrProp:$prop);
  let assemblyFormat = "(`prop` $prop^)? attr-dict";
}

// CHECK: error: 'ref' of 'prop-dict' unsupported
def PropertyDictRef : TEST_Op<"property_dict_ref"> {
  let assemblyFormat = "prop-dict custom<Dict>(ref(prop-dict)) attr-dict";
}

// CHECK: error: 'prop-dict' directive can only be used as a top-level directive
def PropertyDictType : TEST_Op<"property_dict_type"> {
  let assemblyFormat = "type(prop-dict) attr-dict";
}

// CHECK: error: properties cannot be used as children to a `type` directive
def PropertyType : TEST_Op<"property_type"> {
  let arguments = (ins BIR_AttrProp:$prop);
  let assemblyFormat = "type($prop) attr-dict";
}

// CHECK: error: 'qualified' directive expects an attribute or a `type` directive
def QualifiedOperand : TEST_Op<"qualified_operand"> {
  let arguments = (ins AnyValue:$source);
  let assemblyFormat = "qualified($source) attr-dict";
}

// CHECK: error: 'prop-dict' directive has already been seen
def RepeatedDict : TEST_Op<"repeated_dict"> {
  let assemblyFormat = "prop-dict prop-dict attr-dict";
}

// CHECK: error: 'successors' directive creates overlap in format
def RepeatedSuccessor : TEST_Op<"repeated_successor"> {
  let successors = (successor AnySuccessor:$target);
  let assemblyFormat = "$target successors attr-dict";
}

// CHECK: error: successors can only be used at the top level or in a ref directive
def SuccessorType : TEST_Op<"successor_type"> {
  let successors = (successor AnySuccessor:$dest);
  let assemblyFormat = "type($dest) attr-dict";
}

// CHECK: error: literals may only be used in the top-level section of the format
def TypeLiteral : TEST_Op<"type_literal"> {
  let assemblyFormat = "type(`i32`) attr-dict";
}

// CHECK: error: regions can only be used at the top level or in a ref directive
def TypeOfRegion : TEST_Op<"type_of_region"> {
  let regions = (region AnyRegion:$body);
  let assemblyFormat = "type($body) attr-dict";
}
