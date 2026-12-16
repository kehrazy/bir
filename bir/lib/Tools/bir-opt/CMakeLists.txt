llvm_add_library(BIROptLib
  BirOptMain.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Tools/bir-opt

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRArchitectureRegistry
  BIRIR
  BIRParser
  MLIRSupport
  )
