set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-lift
  bir-lift.cpp

  DEPENDS
  BIRArchitectureIncGen
  BIRRISCVEnumsIncGen
  BIRX86IncGen
  )

target_link_libraries(bir-lift PRIVATE
  BIRAnalysis
  BIRArchitectureRegistry
  BIRIR
  BIRRISCV
  BIRX86
  )

if(LLVM_INCLUDE_TESTS)
  target_compile_definitions(bir-lift PRIVATE BIR_INCLUDE_TESTS)
  target_link_libraries(bir-lift PRIVATE BIRSCF)
  target_sources(bir-lift PRIVATE
    ${BIR_SOURCE_DIR}/test/lib/Analysis/TestDataFlow.cpp
    ${BIR_SOURCE_DIR}/test/lib/Analysis/TestExecution.cpp
    )
endif()
