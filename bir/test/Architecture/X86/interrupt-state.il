gif = 0
gif = 1
uif = 0
uif = 1
rflags = (load(rflags) & -2 | zext(load(uif)) : i64 {flags = #x86.carry_bit})
scf.if (trunc((load(rflags) & -2 | zext(load(uif)) : i64 {flags = #x86.carry_bit})) : i1) {
  jump 20 : i64
}
