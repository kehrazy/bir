x86.monitor load(rax), load(ecx), load(edx)
x86.mwait load(eax), load(ecx)
x86.monitor load(rax), load(ecx), load(edx) extended
x86.mwait load(eax), load(ecx) timeout load(ebx)
x86.monitor load(fsbase) + zext(load(eax)) : i64, load(ecx), load(edx)
x86.umonitor load(rcx)
x86.umonitor load(gsbase) + load(rdx)
