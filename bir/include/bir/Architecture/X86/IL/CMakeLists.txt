set(LLVM_TARGET_DEFINITIONS X86.td)
bir_tablegen(X86Ops.h.inc -gen-op-decls)
bir_tablegen(X86Ops.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRX86IncGen)
