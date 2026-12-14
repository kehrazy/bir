// RUN: bir-tblgen -print-records %s | FileCheck %s

include "bir/IR/OpBase.td"

// CHECK-LABEL: def Test_Add
// CHECK-DAG: string opName = "add"
// CHECK-DAG: string cppNamespace = "::bir"
// CHECK-DAG: dag arguments = (ins AnyBits:$lhs, AnyBits:$rhs)
// CHECK-DAG: dag results = (outs AnyBits:$sum)
def Test_Add : BIR_Op<"add", [SameOperandsAndResultType, Commutative]> {
  let arguments = (ins AnyBits:$lhs, AnyBits:$rhs);
  let results = (outs AnyBits:$sum);
}
