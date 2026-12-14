// RUN: not bir-tblgen -gen-op-defs %s 2>&1 | FileCheck %s

include "bir/IR/OpBase.td"

// CHECK: error: operand 'value' is already bound
def Test_Duplicate : BIR_Op<"duplicate"> {
  let arguments = (ins AnyValue:$value);
  let assemblyFormat = "$value `,` $value attr-dict";
}
