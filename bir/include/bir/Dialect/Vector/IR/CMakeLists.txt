set(LLVM_TARGET_DEFINITIONS VectorOps.td)
bir_tablegen(VectorOps.h.inc -gen-op-decls)
bir_tablegen(VectorOps.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRVectorIncGen)
