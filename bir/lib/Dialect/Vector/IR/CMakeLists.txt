llvm_add_library(BIRVector
  VectorOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Dialect/Vector/IR

  DEPENDS
  BIRVectorIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
