llvm_add_library(BIRX86IL
  X86.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/X86/IL

  DEPENDS
  BIRX86IncGen
  BIRBuiltinOpsIncGen
  BIRControlFlowInterfacesIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
