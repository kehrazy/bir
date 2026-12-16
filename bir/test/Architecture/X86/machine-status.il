cr0 = load(cr0) & -9
cr0 = load(cr0) & -15 | zext(load([load(rax)] : i16)) : i64 & 15
cr0 = load(cr0) & -15 | zext(load(cx)) : i64 & 15
[load(rax)] : i16 = trunc(load(cr0)) : i16
eax = trunc(load(cr0)) : i32
rcx = load(cr0)
