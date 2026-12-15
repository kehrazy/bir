// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// CHECK-LABEL: AttributeType::parse(
// CHECK: result.addTypes(valueAttr.getType());
def AttributeType : TEST_Op<"attribute_type", [
    TypesMatchWith<"expected result type to match the attribute type",
                   "value", "result", "$_self">
  ]> {
  let arguments = (ins BIR_IntegerAttr:$value);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "attr-dict $value";
}

// An absent optional operand must never index the empty result type list.
// CHECK-LABEL: OptionalType::parse(
// CHECK: if (!inputOperands.empty()) {
// CHECK: parser.resolveOperands(inputOperands, resultTypes[0], inputOperandsLoc, result.operands)
// CHECK: result.addTypes(resultTypes);
def OptionalType : TEST_Op<"optional_type", [
    OptionalTypesMatchWith<"expected matching types", "result", "input",
                           "$_self">
  ]> {
  let arguments = (ins Optional<AnyValue>:$input);
  let results = (outs Optional<AnyValue>:$result);
  let assemblyFormat = "(`(` $input^ `:` type($result) `)`)? attr-dict";
}

// CHECK-LABEL: TransformType::verifyInvariantsImpl(
// CHECK: ::bir::IntegerType::get(this->getInstruction()->getContext(), 1)
// CHECK-LABEL: TransformType::parse(
// CHECK: for (::bir::Type type : inputTypes)
// CHECK: result.addTypes(::bir::IntegerType::get(parser.getContext(), 1));
def TransformType : TEST_Op<"transform_type", [
    TypesMatchWith<"expected i1 result", "input", "result",
                   "::bir::IntegerType::get($_ctxt, 1)">
  ]> {
  let arguments = (ins AnyBits:$input);
  let results = (outs AnyValue:$result);
  let assemblyFormat = "$input attr-dict `:` type($input)";
}

// CHECK-LABEL: VariadicType::parse(
// CHECK: result.addTypes(llvm::make_range(inputsTypes.begin(), inputsTypes.end()));
def VariadicType : TEST_Op<"variadic_type", [
    RangedTypesMatchWith<"expected matching types", "inputs", "outputs",
                         "llvm::make_range($_self.begin(), $_self.end())">
  ]> {
  let arguments = (ins Variadic<AnyValue>:$inputs);
  let results = (outs Variadic<AnyValue>:$outputs);
  let assemblyFormat = "`(` $inputs `)` attr-dict `:` type($inputs)";
}
