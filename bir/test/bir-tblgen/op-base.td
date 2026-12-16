// RUN: bir-tblgen -print-records %s | FileCheck %s
// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=DECL --implicit-check-not=mlir/IR
// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s --check-prefix=DEF

include "bir/IR/OpBase.td"

// DECL-LABEL: class Add : public ::bir::Op<Add,
// DECL-SAME: ::bir::OpTrait::NOperands<2>::Impl
// DECL-SAME: ::bir::OpTrait::IsCommutative
// DECL: ::bir::TypedValue<::bir::IntegerType> getLhs() const
// DECL: ::bir::OpOperand &getLhsMutable()
// DECL: ::bir::TypedValue<::bir::IntegerType> getSum() const
// DECL: static Add create(::bir::OpBuilder &odsBuilder, ::bir::Value lhs, ::bir::Value rhs)
// DECL: static Add create(::bir::OpBuilder &odsBuilder, ::bir::Location odsLoc, ::bir::Value lhs, ::bir::Value rhs)
// DEF-LABEL: Add Add::create
// DEF: return create(odsBuilder, odsBuilder.getLoc(), sum, lhs, rhs);
// DEF: ::bir::InstructionName::get<Add>(odsLoc.getContext())
// DEF: build(odsBuilder, odsState, sum, lhs, rhs)
// DEF-LABEL: void Add::build
// DEF: odsState.addTypes(odsState.operands.front().getType())
// DEF-LABEL: ::llvm::LogicalResult Add::verifyInvariantsImpl
// DEF: ::llvm::isa<::bir::IntegerType>(getInstruction()->getOperand(0).getType())
// DEF-NEXT: return emitOpError("operand #0 must be bit string, but got ") << getInstruction()->getOperand(0).getType()
// CHECK-LABEL: def Test_Add
// CHECK-DAG: string opName = "add"
// CHECK-DAG: string cppNamespace = "::bir"
// CHECK-DAG: dag arguments = (ins AnyBits:$lhs, AnyBits:$rhs)
// CHECK-DAG: dag results = (outs AnyBits:$sum)
def Test_Add : BIR_Op<"add", [SameOperandsAndResultType, Commutative]> {
  let arguments = (ins AnyBits:$lhs, AnyBits:$rhs);
  let results = (outs AnyBits:$sum);
}

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::bir::test";
}

// DECL-LABEL: namespace bir::test {
// DECL: class Halt : public ::bir::Op<Halt,
// DECL: return ::llvm::StringLiteral("test.halt");
// DEF-LABEL: namespace bir::test {
// DEF: Halt Halt::create
def Test_Halt : Op<Test_Dialect, "halt">;
