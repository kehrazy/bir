eax = (load(eax) + 1 { written = [cf, pf, af, zf, sf, of] })
rflags = (load(rflags) & -1025 { written = [df] })
rflags = (load(rflags) | 1024 { written = [df] })
scf.if ((load(eax) + 1 { written = [cf, pf, af, zf, sf, of] }) u< load(eax)) {
  jump 9 : i64
}
rflags = (load(rflags) & -262145 { written = [ac] })
rflags = (load(rflags) | 262144 { written = [ac] })
