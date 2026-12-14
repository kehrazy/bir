set(LLVM_TARGET_DEFINITIONS SCFOps.td)
bir_tablegen(SCFOps.h.inc -gen-op-decls)
bir_tablegen(SCFOps.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRSCFIncGen)
