set(LLVM_TARGET_DEFINITIONS Architectures.td)
bir_tablegen(Architectures.h.inc -gen-architecture-decls)
add_public_tablegen_target(BIRArchitectureIncGen)

add_subdirectory(Python)
add_subdirectory(RISCV)
add_subdirectory(X86)
