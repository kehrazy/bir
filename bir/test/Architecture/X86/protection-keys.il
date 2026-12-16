scf.if (load(ecx) == 0) {
  parallel_store(eax, edx) = (load(pkru), 0 : i32)
} else {
  trap 13 : i8
}
scf.if ((load(ecx) | load(edx)) == 0) {
  pkru = load(eax)
} else {
  trap 13 : i8
}
