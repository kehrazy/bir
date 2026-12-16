scf.if (trunc(load(cs)) : i2 == 0) {
  x86.halt
} else {
  trap 13 : i8
}
