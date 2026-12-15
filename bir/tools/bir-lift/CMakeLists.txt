set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-lift
  bir-lift.cpp

  DEPENDS
  BIRArchitectureIncGen
  BIRRISCVEnumsIncGen
  BIRX86IncGen
  )

target_link_libraries(bir-lift PRIVATE
  BIRArchitectureRegistry
  BIRIR
  BIRRISCV
  BIRX86
  )
