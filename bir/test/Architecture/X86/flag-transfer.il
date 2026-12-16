rflags = (load(rflags) & -2 {flags = #x86.carry_bit})
scf.if (trunc((load(rflags) & -2 {flags = #x86.carry_bit})) : i1) {
  jump 5 : i64
}
rflags = (load(rflags) | 1 {flags = #x86.carry_bit})
scf.if (trunc((load(rflags) | 1 {flags = #x86.carry_bit})) : i1 ^ 1) {
  jump 8 : i64
}
rflags = (load(rflags) ^ 1 {flags = #x86.complement_carry})
scf.if (trunc((load(rflags) ^ 1 {flags = #x86.complement_carry})) : i1) {
  jump 11 : i64
}
ah = (trunc(load(rflags)) : i8 & -43 { read = [cf, pf, af, zf, sf] }) | 2
rflags = (load(rflags) & -214 | zext(load(ah) & -43) : i64 {flags = #x86.status_bits})
scf.if (trunc(((load(rflags) & -214 | zext(load(ah) & -43) : i64 {flags = #x86.status_bits})) u>> 6) : i1) {
  jump 15 : i64
}
