add_subdirectory(IL)

llvm_add_library(BIRX86Architecture
  X86Architecture.cpp
  PARTIAL_SOURCES_INTENDED

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/X86

  DEPENDS
  BIRArchitectureIncGen
  BIRX86IncGen
  BIRControlFlowInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRX86IL
  )

llvm_add_library(BIRX86
  X86.cpp
  X86AMX.cpp
  X86Crypto.cpp
  X86Lift.cpp
  X86PadLock.cpp
  X86SGX.cpp
  X86System.cpp
  X87.cpp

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
  BIRX86Architecture
  BIRXED
  )
