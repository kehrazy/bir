llvm_add_library(BIRControlFlowInterfaces
  PARTIAL_SOURCES_INTENDED
  ControlFlowInterfaces.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Interfaces

  DEPENDS
  BIRControlFlowInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )

llvm_add_library(BIRFlagInterfaces
  PARTIAL_SOURCES_INTENDED
  FlagInterfaces.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Interfaces

  DEPENDS
  BIRFlagInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )

llvm_add_library(BIRSideEffectInterfaces
  PARTIAL_SOURCES_INTENDED
  SideEffectInterfaces.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Interfaces

  DEPENDS
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
