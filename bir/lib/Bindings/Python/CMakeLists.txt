find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
find_package(nanobind CONFIG REQUIRED)

nanobind_add_module(_bir NB_STATIC BIRModule.cpp)
set_target_properties(_bir PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
add_dependencies(_bir BIRPythonIncGen BIRRISCVIncGen BIRX86IncGen
  BIRSCFIncGen BIRVectorIncGen)
target_link_libraries(_bir PRIVATE BIRAnalysis BIRParser BIRPython
  BIRRISCV BIRSCF BIRVector BIRX86)

if(LLVM_INCLUDE_TESTS)
  target_link_libraries(_bir PRIVATE BIRTestDialect)
  target_compile_definitions(_bir PRIVATE BIR_INCLUDE_TESTS)
  target_sources(_bir PRIVATE
    ${BIR_SOURCE_DIR}/test/lib/Analysis/TestDataFlow.cpp
    ${BIR_SOURCE_DIR}/test/lib/Analysis/TestExecution.cpp
    )
endif()
