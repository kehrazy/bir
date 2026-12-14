set(LLVM_TARGET_DEFINITIONS BuiltinOps.td)
bir_tablegen(BuiltinOps.h.inc -gen-op-decls)
bir_tablegen(BuiltinOps.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRBuiltinOpsIncGen)
