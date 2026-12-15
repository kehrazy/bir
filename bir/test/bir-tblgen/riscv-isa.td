// RUN: bir-tblgen -gen-riscv-isa %s | FileCheck %s
// RUN: bir-tblgen -gen-riscv-extension-deps %s | FileCheck %s --check-prefix=DEPS

include "bir/Architecture/RISCV/ISA.td"

// The generator emits direct edges. D brings in Zicsr through F.
// CHECK-LABEL: case Extension::F:
// CHECK-NEXT: static constexpr Extension implies[] = {Extension::Zicsr};
// CHECK-NEXT: 2, 2}, false, 0, implies};
// CHECK-LABEL: case Extension::D:
// CHECK-NEXT: static constexpr Extension implies[] = {Extension::F};

// CHECK-LABEL: case Extension::Zilx:
// CHECK-NEXT: 0, 1}, true, 0, {}};

// CHECK-LABEL: case Extension::Zvl256b:
// CHECK-NEXT: static constexpr Extension implies[] = {Extension::Zvl128b};
// CHECK-NEXT: 1, 0}, false, 256, implies};

// DEPS: zve64d zve64f d
// DEPS-NEXT: v zve64d zvl128b
// DEPS: zvkn zvkned zvknhb zvkb zvkt
