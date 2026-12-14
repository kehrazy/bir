add_bir_unittest(BIRArchitectureTests
  ArchitectureTest.cpp
  PythonTest.cpp
  RISCVTest.cpp
  X86Test.cpp
  X86VectorTest.cpp

  DEPENDS
  BIRBuiltinOpsIncGen
  BIRPythonIncGen
  BIRSCFIncGen
  BIRVectorIncGen
  BIRX86IncGen
  )

target_link_libraries(BIRArchitectureTests PRIVATE
  BIRIR
  BIRPython
  BIRRISCV
  BIRSCF
  BIRVector
  BIRX86
  )
