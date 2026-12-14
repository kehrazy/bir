llvm_add_library(BIRX86
  X86.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/X86

  DEPENDS
  BIRX86IncGen
  BIRControlFlowInterfacesIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRControlFlowInterfaces
  BIRFlagInterfaces
  BIRSideEffectInterfaces
  )
