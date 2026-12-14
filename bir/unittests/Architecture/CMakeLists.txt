add_bir_unittest(BIRArchitectureTests
  PythonTest.cpp
  RISCVTest.cpp
  X86Test.cpp

  DEPENDS
  BIRPythonIncGen
  BIRRISCVIncGen
  BIRX86IncGen
  )

target_link_libraries(BIRArchitectureTests PRIVATE
  BIRIR
  BIRPython
  BIRRISCV
  BIRX86
  )
