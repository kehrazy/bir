set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-opt
  bir-opt.cpp

  DEPENDS
  BIRPythonIncGen
  BIRX86IncGen
  BIRSCFIncGen
  BIRVectorIncGen
  )

target_link_libraries(bir-opt PRIVATE
  BIROptLib
  BIRPython
  BIRRISCV
  BIRX86Architecture
  BIRSCF
  BIRVector
  )
