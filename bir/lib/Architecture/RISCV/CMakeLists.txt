llvm_add_library(BIRRISCV
  IL/Atomic.cpp
  IL/Float.cpp
  IL/FloatConvert.cpp
  IL/Packed.cpp
  IL/PackedPair.cpp
  IL/PackedWide.cpp
  IL/PackedWord.cpp
  IL/RISCV.cpp
  IL/ScalarCrypto.cpp
  IL/System.cpp
  IL/Tile.cpp
  IL/VectorCrypto.cpp
  IL/VectorFP.cpp
  IL/VectorFixed.cpp
  IL/VectorInteger.cpp
  IL/VectorMemory.cpp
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
