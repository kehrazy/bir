// RUN: bir-tblgen -gen-riscv-isa %s | FileCheck %s

include "bir/Architecture/RISCV/ISA.td"

// The generator emits direct edges. D brings in Zicsr through F.
// CHECK-LABEL: case Extension::F:
// CHECK-NEXT: static constexpr Extension implies[] = {Extension::Zicsr};
// CHECK-NEXT: 2, 2}, false, implies};
// CHECK-LABEL: case Extension::D:
// CHECK-NEXT: static constexpr Extension implies[] = {Extension::F};

// CHECK-LABEL: case Extension::Zilx:
// CHECK-NEXT: 0, 1}, true, {}};
