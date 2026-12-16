parallel_store(fcw, fsw, ftw, fop, fip, fdp, fcs, fds) = (895 : i16, 0 : i16, -1 : i16, 0 : i11, 0 : i64, 0 : i64, 0 : i16, 0 : i16)
fsw = load(fsw) & 32512
fcw = load([load(rax)] : i16)
[load(rax)] : i16 = load(fcw)
ax = load(fsw)
[load(rax)] : i16 = load(fsw)
ftw = -1
ftw = -1
nop
nop
nop
nop
parallel_store(ftop, fc1) = (load(ftop) - 1, 0 : i1)
parallel_store(ftop, fc1) = (load(ftop) + 1, 0 : i1)
scf.if (trunc(load(fsw) u>> 7) : i1) {
  trap 16 : i8
}
[load(rax)] : i16 = load(fcw)
