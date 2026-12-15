llvm_add_library(BIRRISCV
  IL/RISCV.cpp
  IL/Tile.cpp
  IL/Packed.cpp
  IL/PackedPair.cpp
  IL/PackedWide.cpp
  IL/PackedWord.cpp
  IL/System.cpp
  IL/Float.cpp
  IL/FloatConvert.cpp
  IL/ScalarCrypto.cpp
  IL/Atomic.cpp
  IL/VectorInteger.cpp
  IL/VectorFP.cpp
  IL/VectorMemory.cpp
  IL/VectorCrypto.cpp
  IL/VectorFixed.cpp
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
  BIRRISCVDecoderGen
  BIRRISCVEnumsIncGen
  BIRRISCVIncGen
  BIRSCFIncGen
  BIRSideEffectInterfacesIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRSCF
  )
