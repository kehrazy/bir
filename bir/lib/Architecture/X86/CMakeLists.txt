llvm_add_library(BIRX86
  X86.cpp
  X86Lift.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/X86

  DEPENDS
  BIRX86IncGen
  BIRBuiltinOpsIncGen
  BIRControlFlowInterfacesIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen
  BIRVectorIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRVector
  BIRXED
  )
