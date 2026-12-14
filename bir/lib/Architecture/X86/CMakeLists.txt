add_subdirectory(IL)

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
  BIRSCFIncGen
  BIRVectorIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRSCF
  BIRVector
  BIRX86IL
  BIRXED
  )
