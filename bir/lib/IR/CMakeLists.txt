llvm_add_library(BIRIR
  Architecture.cpp
  AsmPrinter.cpp
  BIRContext.cpp
  Builders.cpp
  BuiltinAttributes.cpp
  BuiltinOps.cpp
  BuiltinTypes.cpp
  Diagnostics.cpp
  Instruction.cpp
  InstructionSupport.cpp
  Location.cpp
  PatternMatch.cpp
  Value.cpp
  Verifier.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/IR

  DEPENDS
  BIRBuiltinOpsIncGen
  BIROpAsmInterfaceIncGen

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  MLIRSupport
  )
