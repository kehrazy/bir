llvm_add_library(BIRControlFlowInterfaces
  ControlFlowInterfaces.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Interfaces

  DEPENDS
  BIRControlFlowInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
