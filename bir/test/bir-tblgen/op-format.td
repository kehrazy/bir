// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

// CHECK-LABEL: ::bir::ParseResult Cast::parse(
// CHECK: parser.parseLParen()
// CHECK: parser.parseOperand(result.operands[0])
// CHECK: parser.parseRParen()
// CHECK: parser.parseColon()
// CHECK: parser.parseType(result.types[0])
// CHECK: parser.parseOptionalAttrDict(result.attributes)
// CHECK-LABEL: void Cast::print(
// CHECK: _odsPrinter << "(";
// CHECK-NEXT: _odsPrinter << getInput();
// CHECK-NEXT: _odsPrinter << ")";
// CHECK: _odsPrinter << getInstruction()->getResultType(0);
// CHECK: _odsPrinter.printOptionalAttrDict(getInstruction()->getAttrs());
def Test_Cast : BIR_Op<"cast"> {
  let arguments = (ins AnyBits:$input);
  let results = (outs AnyBits:$result);
  let assemblyFormat = "`(` $input `)` `:` type($result) attr-dict";
}

// CHECK-LABEL: ::bir::ParseResult Compare::parse(
// CHECK: parser.parseOperand(result.operands[1])
// CHECK: parser.parseComma()
// CHECK: parser.parseOperand(result.operands[0])
// CHECK: result.types[0] = parser.getBuilder().getIntegerType(1);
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
// CHECK: result.operands.resize(1);
// CHECK: if (::llvm::succeeded(parser.parseOptionalComma()))
// CHECK: parser.parseOperand(result.operands.emplace_back())
// CHECK-LABEL: void WithOptional::print(
// CHECK: if (getExtra())
// CHECK: _odsPrinter << ",";
// CHECK: _odsPrinter << getExtra();
def Test_WithOptional : BIR_Op<"with_optional"> {
  let arguments = (ins AnyBits:$input, Optional<AnyBits>:$extra);
  let assemblyFormat = "`(` $input (`,` $extra^)? `)` attr-dict";
}
