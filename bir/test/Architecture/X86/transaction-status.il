rflags = (load(rflags) & -2262 | select(load(transactional), 0 : i64, 64 : i64) : i64 {flags = #x86.arithmetic_bits})
scf.if (trunc(((load(rflags) & -2262 | select(load(transactional), 0 : i64, 64 : i64) : i64 {flags = #x86.arithmetic_bits})) u>> 6) : i1) {
  jump 15 : i64
}
scf.if (trunc((load(rflags) & -2262 | select(load(transactional), 0 : i64, 64 : i64) : i64 {flags = #x86.arithmetic_bits})) : i1) {
  jump 12 : i64
}
