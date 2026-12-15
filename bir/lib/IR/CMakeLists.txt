llvm_add_library(BIRIR
  Architecture.cpp
  AsmPrinter.cpp
  BIRContext.cpp
  Builders.cpp
  BuiltinAttributes.cpp
  BuiltinOps.cpp
  BuiltinTypes.cpp
  Diagnostics.cpp
  DialectResourceBlobManager.cpp
  Instruction.cpp
  InstructionSupport.cpp
  Location.cpp
  PatternMatch.cpp
  Region.cpp
  Value.cpp
  Verifier.cpp

  ../Interfaces/ControlFlowInterfaces.cpp
  ../Interfaces/DataFlowInterfaces.cpp
  ../Interfaces/FlagInterfaces.cpp
  ../Interfaces/SideEffectInterfaces.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/IR

  DEPENDS
  BIRArchitectureInterfacesIncGen
  BIRBuiltinOpsIncGen
  BIRBuiltinTypesIncGen
  BIRControlFlowInterfacesIncGen
  BIRDataFlowInterfacesIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen
  BIROpAsmInterfaceIncGen

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  MLIRSupport
  )
