add_bir_unittest(BIRArchitectureTests
  ArchitectureTest.cpp
  PythonTest.cpp
  RISCVTest.cpp
  X86Test.cpp

  DEPENDS
  BIRBuiltinOpsIncGen
  BIRPythonIncGen
  BIRX86IncGen
  )

target_link_libraries(BIRArchitectureTests PRIVATE
  BIRIR
  BIRPython
  BIRRISCV
  BIRX86
  )
