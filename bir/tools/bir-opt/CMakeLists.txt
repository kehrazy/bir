set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-opt
  bir-opt.cpp

  DEPENDS
  BIRArchitectureIncGen
  BIRPythonIncGen
  BIRRISCVIncGen
  BIRX86IncGen
  BIRSCFIncGen
  BIRVectorIncGen
  )

target_link_libraries(bir-opt PRIVATE
  BIRArchitectureRegistry
  BIROptLib
  BIRPython
  BIRRISCV
  BIRX86Architecture
  BIRSCF
  BIRVector
  )

if(LLVM_INCLUDE_TESTS)
  target_compile_definitions(bir-opt PRIVATE BIR_INCLUDE_TESTS)
  target_link_libraries(bir-opt PRIVATE BIRTestDialect BIRTestIR)
endif()
