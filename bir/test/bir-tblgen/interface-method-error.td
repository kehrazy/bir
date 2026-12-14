// RUN: not bir-tblgen -gen-object-interface-decls %s 2>&1 | FileCheck %s

include "bir/IR/Interface.td"

// CHECK: error: expected distinct named arguments for getCost
def CostInterface : ObjectInterface<"CostInterface"> {
  let methods = [
    InterfaceMethod<"", "unsigned", "getCost", (ins "unsigned")>
  ];
}
