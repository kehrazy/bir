// RUN: not bir-tblgen -gen-typedef-defs %s 2>&1 | FileCheck %s

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
}

// CHECK: error: builder `get` conflicts with an existing builder
// CHECK: A new builder with signature:
// CHECK: get(::bir::BIRContext *context, unsigned count)
// CHECK: is shadowed by an existing builder with signature:
// CHECK: get(::bir::BIRContext *context, unsigned width)
def Test_Index : TypeDef<Test_Dialect, "Index"> {
  let mnemonic = "index";
  let parameters = (ins "unsigned":$width);
  let builders = [TypeBuilder<(ins "unsigned":$count)>];
  let hasCustomAssemblyFormat = 1;
}
