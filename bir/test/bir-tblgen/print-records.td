// RUN: bir-tblgen -print-records %s | FileCheck %s

class Field<int n> {
  int width = n;
}

// CHECK-LABEL: def Word
// CHECK: int width = 32
def Word : Field<32>;
