al = sext(trunc(load(rflags)) : i1) : i8
rflags = (load(rflags) | 1 {flags = #x86.carry_bit})
al = sext(trunc((load(rflags) | 1 {flags = #x86.carry_bit})) : i1) : i8
