parallel_store(eax, edx) = (trunc(load(x86.msr(load(ecx)) : ref<i64>)) : i32, trunc(load(x86.msr(load(ecx)) : ref<i64>) u>> 32) : i32)
x86.msr(load(ecx)) : ref<i64> = zext(load(edx)) : i64 << 32 | zext(load(eax)) : i64
x86.msr(load(ecx)) : ref<i64> = zext(load(edx)) : i64 << 32 | zext(load(eax)) : i64 {x86.ordering = #x86.non_serializing}
r19 = load(x86.msr(123 : i32) : ref<i64>)
x86.msr(123 : i32) : ref<i64> = load(r19) {x86.ordering = #x86.non_serializing}
rbx = load(x86.user_msr(load(rcx)) : ref<i64>)
x86.user_msr(load(rcx)) : ref<i64> = load(rbx)
r19 = load(x86.user_msr(load(r23)) : ref<i64>)
x86.user_msr(load(r23)) : ref<i64> = load(r19)
r9 = load(x86.user_msr(zext(123 : i32) : i64) : ref<i64>)
x86.user_msr(zext(123 : i32) : i64) : ref<i64> = load(r9)
exchange(gsbase, x86.msr(-1073741566 : i32) : ref<i64>)
