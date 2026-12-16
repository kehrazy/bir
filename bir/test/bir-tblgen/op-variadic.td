// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s --check-prefix=DEF

include "bir/IR/OpBase.td"

// DECL-LABEL: class Call : public ::bir::Op<Call,
// DECL-SAME: ::bir::OpTrait::VariadicResults
// DECL-SAME: ::bir::OpTrait::AtLeastNOperands<1>::Impl
// DECL: ::bir::OperandRange getArgs() const
// DECL-NEXT: return getInstruction()->getOperands().drop_front(1);
// DECL: ::bir::ResultRange getOutputs() const
// DECL: static Call create(::bir::OpBuilder &odsBuilder, ::llvm::ArrayRef<::bir::Type> outputs, ::bir::Value callee, ::bir::ValueRange args)
// DEF-LABEL: void Call::build
// DEF: odsState.addOperands(callee);
// DEF-NEXT: odsState.addOperands(args);
// DEF-NEXT: odsState.addTypes(outputs);
// DEF-LABEL: ::llvm::LogicalResult Call::verifyInvariantsImpl
// DEF: for (unsigned odsIndex = 1; odsIndex < getInstruction()->getNumOperands();
// DEF: for (unsigned odsIndex = 0; odsIndex < getInstruction()->getNumResults();
def Test_Call : BIR_Op<"call"> {
  let arguments = (ins AnyValue:$callee, Variadic<AnyBits>:$args);
  let results = (outs Variadic<AnyBits>:$outputs);
}

// DECL-LABEL: class Return : public ::bir::Op<Return,
// DECL: ::bir::TypedValue<::bir::Type> getValue() const
// DECL-NEXT: if (getInstruction()->getNumOperands() == 0) return {};
// DEF-LABEL: void Return::build
// DEF: if (value)
// DEF-NEXT: odsState.addOperands(value);
// DEF-LABEL: ::llvm::LogicalResult Return::verifyInvariantsImpl
// DEF: if (getInstruction()->getNumOperands() > 1)
def Test_Return : BIR_Op<"return"> {
  let arguments = (ins Optional<AnyValue>:$value);
}
