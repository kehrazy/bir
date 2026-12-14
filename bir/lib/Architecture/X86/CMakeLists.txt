llvm_add_library(BIRX86
  X86.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/X86

  DEPENDS
  BIRX86IncGen
  BIRBuiltinOpsIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRXED
  )
