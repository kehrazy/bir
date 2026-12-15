// RUN: not bir-tblgen -gen-architecture-decls %s 2>&1 | FileCheck %s

include "bir/Architecture/ArchitectureBase.td"

// CHECK: error: duplicate architecture option '--vm-width'
def VM : Architecture<"vm"> {
  let options = [Option<"a", "width", "unsigned", "", "Width">,
                 Option<"b", "width", "unsigned", "", "Width">];
}
