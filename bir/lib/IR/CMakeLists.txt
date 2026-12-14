llvm_add_library(BIRIR
  BIRContext.cpp
  Types.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/IR

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  MLIRSupport
  )
