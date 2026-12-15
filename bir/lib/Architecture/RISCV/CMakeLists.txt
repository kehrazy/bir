llvm_add_library(BIRRISCV
  IL/RISCV.cpp
  ISA.cpp
  RISCV.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/RISCV

  DEPENDS
  BIRArchitectureIncGen
  BIRBuiltinOpsIncGen
  BIRRISCVDecoderGen
  BIRRISCVEnumsIncGen
  BIRRISCVIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
