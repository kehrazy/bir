// RUN: bir-tblgen -gen-architecture-decls %s | FileCheck %s

include "bir/Architecture/ArchitectureBase.td"

// The same local argument is scoped independently by both architectures.
def Native : Architecture<"native"> {
  let options = [Option<"width", "width", "unsigned", "64", "Address width">];
}
def VM : Architecture<"vm"> {
  let options = [Option<"width", "width", "unsigned", "32", "Operand width">,
                 ListOption<"features", "features", "std::string", "Features">];
}

// CHECK-LABEL: struct NativeOptions
// CHECK: Option<unsigned> width{{.*}}"native-width"
// CHECK-SAME: ::llvm::cl::init(64)
// CHECK: registerNativeArchitecture()
// CHECK-LABEL: struct VMOptions
// CHECK: Option<unsigned> width{{.*}}"vm-width"
// CHECK-SAME: ::llvm::cl::init(32)
// CHECK: ListOption<std::string> features{{.*}}"vm-features"
// CHECK: registerVMArchitecture()
