llvm_add_library(BIRArchitectureRegistry
  ArchitectureRegistry.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Tools

  LINK_LIBS PUBLIC
  BIRIR
  MLIRPassOptions
  )

add_subdirectory(bir-opt)
