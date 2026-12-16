// RUN: not bir-tblgen -gen-riscv-isa %s 2>&1 | FileCheck %s

include "mlir/IR/EnumAttr.td"

// CHECK: error: expected a RISCVExtension
def Extension : I32Enum<"Extension", "invalid ISA", [I32EnumCase<"I", 0>]>;
