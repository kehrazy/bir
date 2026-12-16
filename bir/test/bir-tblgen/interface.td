// RUN: bir-tblgen -gen-object-interface-decls %s | FileCheck %s

include "bir/IR/Interface.td"

// CHECK-LABEL: namespace sample
// CHECK-LABEL: class CostInterface : public
// CHECK: unsigned getCost(unsigned count) const
def Cost : ObjectInterface<"CostInterface"> {
  let cppNamespace = "::sample";
  let methods = [
    InterfaceMethod<"", "unsigned", "getCost", (ins "unsigned":$count)>
  ];
}
