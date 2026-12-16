ax = x86.rdrand : i16#0
scf.if (x86.rdrand : i16#1) {
  jump 6 : i64
}
ecx = x86.rdseed : i32#0
scf.if (0 : i1) {
  jump 11 : i64
}
rdx = x86.rdseed : i64#0
scf.if (x86.rdseed : i64#1 ^ 1) {
  jump 11 : i64
}
