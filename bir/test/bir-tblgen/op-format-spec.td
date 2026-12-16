// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

// This file contains tests for the specification of the declarative op format.

include "bir/IR/OpBase.td"

def TestDialect : Dialect {
  let name = "test";
}
class TestFormat_Op<string fmt, list<Trait> traits = []>
    : Op<TestDialect, "format_op", traits> {
  let assemblyFormat = fmt;
}

//===----------------------------------------------------------------------===//
// Directives
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
// attr-dict
//===----------------------------------------------------------------------===//

def DirectiveAttrDictValidA : TestFormat_Op<[{
  attr-dict
}]>;
def DirectiveAttrDictValidB : TestFormat_Op<[{
  attr-dict-with-keyword
}]>;

//===----------------------------------------------------------------------===//
// custom
//===----------------------------------------------------------------------===//

def DirectiveCustomValidA : TestFormat_Op<[{
  custom<MyDirective>($operand) attr-dict
}]>, Arguments<(ins Optional<I64>:$operand)>;
def DirectiveCustomValidB : TestFormat_Op<[{
  custom<MyDirective>($operand, type($operand), type($result)) attr-dict
}]>, Arguments<(ins I64:$operand)>, Results<(outs I64:$result)>;
def DirectiveCustomValidC : TestFormat_Op<[{
  custom<MyDirective>($attr) attr-dict
}]>, Arguments<(ins I64Attr:$attr)>;
def DirectiveCustomValidD : TestFormat_Op<[{
  (`(` custom<MyDirective>($operand)^ `)`)? attr-dict
}]>, Arguments<(ins Optional<I64>:$operand)>;
def DirectiveCustomValidE : TestFormat_Op<[{
  custom<MyDirective>(prop-dict) attr-dict
}]>, Arguments<(ins UnitAttr:$flag)>;
def DirectiveCustomValidF : TestFormat_Op<[{
  $operand custom<MyDirective>(ref($operand)) attr-dict
}]>, Arguments<(ins Optional<I64>:$operand)>;
def DirectiveCustomValidG : TestFormat_Op<[{
  $body custom<MyDirective>(ref($body)) attr-dict
}]> {
  let regions = (region AnyRegion:$body);
}
def DirectiveCustomValidH : TestFormat_Op<[{
  $successor custom<MyDirective>(ref($successor)) attr-dict
}]> {
  let successors = (successor AnySuccessor:$successor);
}

//===----------------------------------------------------------------------===//
// functional-type
//===----------------------------------------------------------------------===//

def DirectiveFunctionalTypeValid : TestFormat_Op<[{
  functional-type(operands, results) attr-dict
}]>;

//===----------------------------------------------------------------------===//
// operands
//===----------------------------------------------------------------------===//

def DirectiveOperandsValid : TestFormat_Op<[{
  operands attr-dict
}]>;

//===----------------------------------------------------------------------===//
// regions
//===----------------------------------------------------------------------===//

def DirectiveRegionsValid : TestFormat_Op<[{
  regions attr-dict
}]>;

//===----------------------------------------------------------------------===//
// results
//===----------------------------------------------------------------------===//

def DirectiveResultsValid : TestFormat_Op<[{
  type(results) attr-dict
}]>;

//===----------------------------------------------------------------------===//
// successors
//===----------------------------------------------------------------------===//

def DirectiveSuccessorsValid : TestFormat_Op<[{
  successors attr-dict
}]>;

//===----------------------------------------------------------------------===//
// type
//===----------------------------------------------------------------------===//

def DirectiveTypeValid : TestFormat_Op<[{
  type(operands) attr-dict
}]>;

//===----------------------------------------------------------------------===//
// Literals
//===----------------------------------------------------------------------===//

def LiteralValid : TestFormat_Op<[{
  `_` `:` `,` `=` `<` `>` `(` `)` `[` `]` `?` `+` `-` `*` ` ` `` `->` `\n` `abc$._`
  attr-dict
}]>;

//===----------------------------------------------------------------------===//
// OIList Element
//===----------------------------------------------------------------------===//

def OIListTrivial : TestFormat_Op<[{
  oilist(`keyword` `(` `)` | `otherkeyword` `(` `)`) attr-dict
}]>;
def OIListSimple : TestFormat_Op<[{
  oilist( `keyword` $arg0 `:` type($arg0)
        | `otherkeyword` $arg1 `:` type($arg1)
        | `thirdkeyword` $arg2 `:` type($arg2) )
  attr-dict
}], [AttrSizedOperandSegments]>, Arguments<(ins Optional<AnyType>:$arg0, Optional<AnyType>:$arg1, Optional<AnyType>:$arg2)>;
def OIListVariadic : TestFormat_Op<[{
  oilist( `keyword` `(` $args0 `:` type($args0) `)`
        | `otherkeyword` `(` $args1 `:` type($args1) `)`
        | `thirdkeyword` `(` $args2 `:` type($args2) `)`)
  attr-dict
}], [AttrSizedOperandSegments]>, Arguments<(ins Variadic<AnyType>:$args0, Variadic<AnyType>:$args1, Variadic<AnyType>:$args2)>;
// CHECK-LABEL: OIListCustom::parse(
// CHECK: parser.parseOptionalKeyword("reduction")
// CHECK: parseReductionClause(parser, arg1Operand, arg1Type)
// CHECK-LABEL: OIListCustom::print(
// CHECK: printReductionClause(_odsPrinter,
def OIListCustom : TestFormat_Op<[{
  oilist( `private` `(` $arg0 `:` type($arg0) `)`
        | `nowait`
        | `reduction` custom<ReductionClause>($arg1, type($arg1))) attr-dict
}], [AttrSizedOperandSegments]>, Arguments<(ins Optional<AnyType>:$arg0, Optional<AnyType>:$arg1)>;
// CHECK-LABEL: OIListOptionalResult::print(
// CHECK: if (false || getOut())
def OIListOptionalResult : TestFormat_Op<[{
  oilist(`to` type($out)) attr-dict
}]>, Results<(outs Optional<AnyType>:$out)>;

// CHECK-LABEL: OIListVariadicResults::print(
// CHECK: if (false || getOut().size())
def OIListVariadicResults : TestFormat_Op<[{
  oilist(`to` type($out)) attr-dict
}]>, Results<(outs Variadic<AnyType>:$out)>;

// CHECK-LABEL: OIListWithSeparator::parse(
// CHECK: parser.parseOptionalComma()
// CHECK: "expected ',' between oilist clauses"
// CHECK: parser.resolveOperands(arg0Operands, arg0Types,
// CHECK: parser.resolveOperands(arg1Operands, arg1Types,
// CHECK-LABEL: OIListWithSeparator::print(
// CHECK: if (oilistClausePrinted)
// CHECK: _odsPrinter << ",";
// CHECK: _odsPrinter << " otherkeyword";
def OIListWithSeparator : TestFormat_Op<[{
  oilist<`,`>( `keyword` $arg0 `:` type($arg0)
             | `otherkeyword` $arg1 `:` type($arg1)) attr-dict
}], [AttrSizedOperandSegments]>, Arguments<(ins Optional<AnyType>:$arg0, Optional<AnyType>:$arg1)>;

//===----------------------------------------------------------------------===//
// Optional Groups
//===----------------------------------------------------------------------===//

def OptionalValidA : TestFormat_Op<[{
  (` ` `` $arg^)? attr-dict
}]>, Arguments<(ins Optional<I32>:$arg)>;

//===----------------------------------------------------------------------===//
// Strings
//===----------------------------------------------------------------------===//

def StringValid : TestFormat_Op<[{ custom<Foo>("foo") attr-dict }]>;

//===----------------------------------------------------------------------===//
// Variables
//===----------------------------------------------------------------------===//

def VariableValidA : TestFormat_Op<[{
  ($attr^)? `:` attr-dict
}]>, Arguments<(ins OptionalAttr<I1Attr>:$attr)>;
def VariableValidB : TestFormat_Op<[{
  (`foo` $attr^)? `:` attr-dict
}]>, Arguments<(ins OptionalAttr<I1Attr>:$attr)>;

//===----------------------------------------------------------------------===//
// Coverage Checks
//===----------------------------------------------------------------------===//

def ZCoverageValidA : TestFormat_Op<[{
  $operand type($operand) type($result) attr-dict
}]>, Arguments<(ins AnyType:$operand)>, Results<(outs AnyType:$result)>;
// CHECK-LABEL: ZCoverageValidB::parse(
// CHECK: parser.resolveOperands(operandOperands, allOperandTypes,
// CHECK: result.addTypes(allResultTypes);
def ZCoverageValidB : TestFormat_Op<[{
  $operand type(operands) type(results) attr-dict
}]>, Arguments<(ins AnyType:$operand)>, Results<(outs AnyType:$result)>;
def ZCoverageValidC : TestFormat_Op<[{
  operands functional-type(operands, results) attr-dict
}]>, Arguments<(ins AnyType:$operand)>, Results<(outs AnyType:$result)>;

// Check that we can infer type equalities from certain traits.
// CHECK-LABEL: ZCoverageValidD::parse(
// CHECK: parser.resolveOperands(allOperands, resultTypes[0],
def ZCoverageValidD : TestFormat_Op<[{
  operands type($result) attr-dict
}], [SameOperandsAndResultType]>, Arguments<(ins AnyType)>,
     Results<(outs AnyType:$result)>;
// CHECK-LABEL: ZCoverageValidE::parse(
// CHECK: result.addTypes(operandTypes[0]);
def ZCoverageValidE : TestFormat_Op<[{
  $operand type($operand) attr-dict
}], [SameOperandsAndResultType]>, Arguments<(ins AnyType:$operand)>,
     Results<(outs AnyType)>;
def ZCoverageValidF : TestFormat_Op<[{
  operands type($other) attr-dict
}], [SameTypeOperands]>, Arguments<(ins AnyType:$operand, AnyType:$other)>;
// CHECK-LABEL: ZCoverageValidG::parse(
// CHECK: parser.resolveOperands(allOperands, ::llvm::concat<const ::bir::Type>(
// CHECK-SAME: otherTypes[0]
def ZCoverageValidG : TestFormat_Op<[{
  operands type($other) attr-dict
}], [AllTypesMatch<["operand", "other"]>]>,
     Arguments<(ins AnyType:$operand, AnyType:$other)>;
def ZCoverageValidH : TestFormat_Op<[{
  operands type($result) attr-dict
}], [AllTypesMatch<["operand", "result"]>]>,
     Arguments<(ins AnyType:$operand)>, Results<(outs AnyType:$result)>;
