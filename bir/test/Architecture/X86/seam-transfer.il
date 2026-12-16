scf.if (load(vmx) & (load(smm) | load(seam)) == 0) {
  if (trunc(load(cs)) : i2 == 0) {
    if (load(vmx_nonroot)) {
      x86.intercept_seam_call(load(vmcs))
    } else {
      if (trunc(load(x86.msr(5121 : i32) : ref<i64>) u>> 11) : i1 & load(mov_ss_shadow) == 0) {
        x86.call_seam(load(vmcs), load(rax))
      } else {
        trap 13 : i8
      }
    }
  } else {
    trap 13 : i8
  }
} else {
  trap 6 : i8
}
scf.if (load(seam) & load(vmx_nonroot) == 0) {
  if (trunc(load(cs)) : i2 == 0) {
    x86.return_from_seam(load(vmcs), load(seam_loader))
  } else {
    trap 13 : i8
  }
} else {
  trap 6 : i8
}
