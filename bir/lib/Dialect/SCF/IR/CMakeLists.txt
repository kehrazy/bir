llvm_add_library(BIRSCF
  SCFOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Dialect/SCF/IR

  DEPENDS
  BIRSCFIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
