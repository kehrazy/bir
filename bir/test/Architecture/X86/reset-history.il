scf.if (trunc(load(cs)) : i2 == 0 & (load(eax) & trunc(load(x86.msr(6106 : i32) : ref<i64>)) : i32) == load(eax)) {
  x86.reset_history load(eax)
} else {
  trap 13 : i8
}
