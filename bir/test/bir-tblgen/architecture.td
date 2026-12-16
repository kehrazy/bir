// RUN: bir-tblgen -gen-architecture-decls %s | FileCheck %s

include "bir/Architecture/ArchitectureBase.td"

// The same local argument is scoped independently by both architectures.
def Native : Architecture<"native"> {
  let interfaces = [HasStackInterface];
  let cppNamespace = "::bir::native";
  let features = [Option<"width", "width", "unsigned", "64", "Address width">,
                  Option<"packed", "packed", "bool", "false", "Packed data">];
}
def VM : Architecture<"vm"> {
  let options = [Option<"width", "width", "unsigned", "32", "Operand width">,
                 ListOption<"features", "features", "std::string", "Features">];
}

// CHECK-LABEL: #ifdef GEN_ARCH_NATIVE_INTERFACES
// CHECK: using Interfaces = InterfaceList<::bir::HasStackInterface>;
// CHECK-LABEL: #ifdef GEN_ARCH_NATIVE_FEATURES
// CHECK: unsigned width = 64;
// CHECK: bool packed = false;
// CHECK: id.AddInteger(width);
// CHECK-NEXT: id.AddBoolean(packed);
// CHECK-LABEL: struct NativeOptions
// CHECK: Option<unsigned> width{{.*}}"native-width"
// CHECK-SAME: ::llvm::cl::init(64)
// CHECK: ::bir::native::Features getFeatures() const
// CHECK-NEXT: return {width.getValue(), packed.getValue()};
// CHECK: registerNativeArchitecture(::bir::ArchitectureRegistry &registry)
// CHECK-NEXT: registry.add<NativeOptions>("native",
// CHECK-LABEL: #ifdef GEN_ARCH_VM_INTERFACES
// CHECK: using Interfaces = InterfaceList<>;
// CHECK-LABEL: struct VMOptions
// CHECK: Option<unsigned> width{{.*}}"vm-width"
// CHECK-SAME: ::llvm::cl::init(32)
// CHECK: ListOption<std::string> features{{.*}}"vm-features"
// CHECK: registerVMArchitecture(::bir::ArchitectureRegistry &registry)
// CHECK-NEXT: registry.add<VMOptions>("vm",
