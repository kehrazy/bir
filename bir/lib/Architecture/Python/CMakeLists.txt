llvm_add_library(BIRPython
  Python.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/Python

  DEPENDS
  BIRPythonIncGen
  BIRControlFlowInterfacesIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRControlFlowInterfaces
  BIRSideEffectInterfaces
  )
