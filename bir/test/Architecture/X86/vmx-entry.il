x86.enter_guest(load(vmcs))
scf.if (trunc(x86.enter_guest(load(vmcs))) : i1) {
  jump 7 : i64
}
(x86.enter_guest(load(vmcs)) resume)
scf.if (trunc((x86.enter_guest(load(vmcs)) resume) u>> 1) : i1) {
  jump 13 : i64
}
x86.call_monitor(load(vmcs))
scf.if (trunc(x86.call_monitor(load(vmcs))) : i1 | trunc(x86.call_monitor(load(vmcs)) u>> 1) : i1) {
  jump 15 : i64
}
scf.if (load(eax) u< 64) {
  x86.switch_ept(load(vmcs), trunc(load(ecx)) : i9, load(eax) == 0 & load(ecx) u< 512)
} else {
  trap 6 : i8
}
