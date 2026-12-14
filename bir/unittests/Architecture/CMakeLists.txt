add_bir_unittest(BIRArchitectureTests
  RISCVTest.cpp
  X86Test.cpp

  DEPENDS
  BIRRISCVIncGen
  BIRX86IncGen
  )

target_link_libraries(BIRArchitectureTests PRIVATE
  BIRIR
  BIRRISCV
  BIRX86
  )
