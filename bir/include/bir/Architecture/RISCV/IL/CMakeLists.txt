set(LLVM_TARGET_DEFINITIONS RISCV.td)
bir_tablegen(RISCVOps.h.inc -gen-op-decls)
bir_tablegen(RISCVOps.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRRISCVIncGen)
