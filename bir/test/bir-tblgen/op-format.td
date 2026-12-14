// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

// CHECK-LABEL: ::bir::ParseResult Cast::parse(
// CHECK: parser.parseLParen()
// CHECK: parser.parseOperand(inputRawOperand, /*allowType=*/true)
// CHECK: parser.parseRParen()
// CHECK: parser.parseColon()
// CHECK: parser.parseCustomTypeWithFallback(type)
// CHECK: resultRawType = type;
// CHECK: parser.parseOptionalAttrDict(result.attributes)
// CHECK: parser.resolveOperands(inputOperands,
// CHECK: result.addTypes(resultTypes);
// CHECK-LABEL: void Cast::print(
// CHECK: _odsPrinter << "(";
// CHECK-NEXT: _odsPrinter << getInput();
// CHECK-NEXT: _odsPrinter << ")";
// CHECK: auto type = getResult().getType();
// CHECK: _odsPrinter.printStrippedAttrOrType(validType);
// CHECK: _odsPrinter.printOptionalAttrDict(getInstruction()->getAttrs(), elidedAttrs);
def Test_Cast : BIR_Op<"cast"> {
  let arguments = (ins AnyBits:$input);
  let results = (outs AnyBits:$result);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

// CHECK-LABEL: ::bir::ParseResult Compare::parse(
// CHECK: parser.parseOperand(rhsRawOperand,
// CHECK: parser.parseComma()
// CHECK: parser.parseOperand(lhsRawOperand,
// CHECK: odsBuildableType0 = parser.getBuilder().getIntegerType(1);
// CHECK: parser.resolveOperands(lhsOperands,
// CHECK: parser.resolveOperands(rhsOperands,
// CHECK: result.addTypes(odsBuildableType0);
// CHECK-LABEL: void Compare::print(
// CHECK: _odsPrinter << getRhs();
// CHECK-NEXT: _odsPrinter << ",";
// CHECK: _odsPrinter << getLhs();
def Test_Compare : BIR_Op<"compare"> {
  let arguments = (ins AnyBits:$lhs, AnyBits:$rhs);
  let results = (outs Bits<1>:$condition);
  let assemblyFormat = "$rhs `,` $lhs attr-dict";
}

// CHECK-LABEL: ::bir::ParseResult WithOptional::parse(
// CHECK: parser.parseOperand(inputRawOperand,
// CHECK: if (::bir::succeeded(parser.parseOptionalComma()))
// CHECK: parseOptionalOperandInto(parser, extraOperands,
// CHECK-LABEL: void WithOptional::print(
// CHECK: if (getExtra())
// CHECK: _odsPrinter << ",";
// CHECK: if (::bir::Value value = getExtra())
// CHECK: _odsPrinter << value;
def Test_WithOptional : BIR_Op<"with_optional"> {
  let arguments = (ins AnyBits:$input, Optional<AnyBits>:$extra);
  let assemblyFormat = "`(` $input (`,` $extra^)? `)` attr-dict";
}
