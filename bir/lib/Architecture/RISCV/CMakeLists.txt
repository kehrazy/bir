llvm_add_library(BIRRISCV
  RISCV.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/RISCV

  DEPENDS
  BIRArchitectureIncGen
  BIRBuiltinOpsIncGen

  LINK_COMPONENTS
  TargetParser

  LINK_LIBS PUBLIC
  BIRIR
  )
