// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

class TEST_Op<string mnemonic, list<Trait> traits = []>
    : Op<Test_Dialect, mnemonic, traits>;

// CHECK-LABEL: CustomRegions::parse(
// CHECK: parseRegions(parser, *bodyRegion, othersRegions)
// CHECK: result.addRegion(std::move(bodyRegion));
// CHECK-NEXT: result.addRegions(othersRegions);
// CHECK-LABEL: CustomRegions::print(
// CHECK: printRegions(_odsPrinter, *this, getBody(), getOthers());
def CustomRegions : TEST_Op<"custom_regions"> {
  let regions = (region AnyRegion:$body, VariadicRegion<AnyRegion>:$others);
  let assemblyFormat = "custom<Regions>($body, $others) attr-dict";
}

// CHECK-LABEL: EqualSegments::parse(
// CHECK: if (lhsOperands.size() != rhsOperands.size())
// CHECK-NEXT: {{.*}}expected equally sized variadic groups
// CHECK: if (firstTypes.size() != secondTypes.size())
// CHECK-NEXT: {{.*}}expected equally sized variadic groups
// CHECK: parser.resolveOperands(::llvm::concat<const ::bir::OpAsmParser::UnresolvedOperand>(lhsOperands, rhsOperands), allOperandTypes
def EqualSegments : TEST_Op<"equal_segments", [
    SameVariadicOperandSize, SameVariadicResultSize]> {
  let arguments = (ins Variadic<AnyValue>:$lhs, Variadic<AnyValue>:$rhs);
  let results = (outs Variadic<AnyValue>:$first, Variadic<AnyValue>:$second);
  let assemblyFormat = [{
    `(` $lhs `)` `(` $rhs `)` attr-dict `:` type(operands)
    `->` `(` type($first) `)` `(` type($second) `)`
  }];
}

// CHECK-LABEL: OptionalRegions::parse(
// CHECK: parser.parseOptionalRegion(*bodyRegion)
// CHECK: parser.parseOptionalRegion(region)
// CHECK-LABEL: OptionalRegions::print(
// CHECK: if (!getBody().empty())
// CHECK: if (!getOthers().empty())
def OptionalRegions : TEST_Op<"optional_regions"> {
  let regions = (region AnyRegion:$body, VariadicRegion<AnyRegion>:$others);
  let assemblyFormat = [{
    ($body^)? (`others` $others^)? attr-dict-with-keyword
  }];
}

// CHECK-LABEL: ResultGroups::parse(
// CHECK: parseResults(parser, firstRawType, optType, restTypes)
// CHECK: optType = optTypes.empty() ? ::bir::Type() : optTypes[0];
// CHECK: parseRefs(parser, firstRawType, optType, restTypes)
// CHECK: {1, static_cast<int32_t>(optTypes.size()), static_cast<int32_t>(restTypes.size())}
// CHECK-SAME: resultSegmentSizes.begin()
// CHECK-LABEL: ResultGroups::print(
// CHECK: printRefs(_odsPrinter, *this, getFirst().getType(), (getOpt() ? getOpt().getType() : ::bir::Type()), getRest().getTypes());
def ResultGroups : TEST_Op<"result_groups", [AttrSizedResultSegments]> {
  let results = (outs AnyValue:$first, Optional<AnyValue>:$opt,
                      Variadic<AnyValue>:$rest);
  let assemblyFormat = [{
    custom<Results>(type($first), type($opt), type($rest))
    custom<Refs>(ref(type($first)), ref(type($opt)), ref(type($rest)))
    attr-dict
  }];
}
