llvm_add_library(BIRRISCV
  ISA.cpp
  RISCV.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/RISCV

  DEPENDS
  BIRArchitectureIncGen
  BIRBuiltinOpsIncGen
  BIRRISCVEnumsIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
