prefetch([load(rax)] : i8), read, locality<0>, data
prefetch([load(rax)] : i8), read, locality<3>, data
prefetch([load(rax)] : i8), read, locality<2>, data
prefetch([load(rax)] : i8), read, locality<1>, data
prefetch([load(rax)] : i8), write, locality<3>, data
prefetch([load(rax)] : i8), write, locality<2>, data
prefetch([load(rax)] : i8), read, locality<3>, data
prefetch([load(rax)] : i8), read, locality<1>, data {x86.cache = #x86.read_shared}
nop
prefetch([66 : i64] : i8), read, locality<3>, instr
prefetch([73 : i64] : i8), read, locality<2>, instr
nop
