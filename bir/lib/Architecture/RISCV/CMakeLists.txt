get_target_property(riscv_sources BIRRISCVDecoderGen SOURCES)
llvm_add_library(BIRRISCV
  ${riscv_sources}
  IL/RISCV.cpp
  ISA.cpp
  RISCV.cpp
  RISCVExtension.cpp
  RISCVLift.cpp
  RISCVOperands.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Architecture/RISCV

  DEPENDS
  BIRArchitectureIncGen
  BIRBuiltinOpsIncGen
  BIRControlFlowInterfacesIncGen
  BIRRISCVDecoderGen
  BIRRISCVEnumsIncGen
  BIRRISCVIncGen
  BIRSCFIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRSCF
  )
