set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-lift
  bir-lift.cpp

  DEPENDS
  BIRX86IncGen
  )

target_link_libraries(bir-lift PRIVATE
  BIRArchitectureRegistry
  BIRIR
  BIRX86
  )
