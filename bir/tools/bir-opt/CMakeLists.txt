set(LLVM_LINK_COMPONENTS Support)

add_bir_tool(bir-opt
  bir-opt.cpp

  DEPENDS
  BIRSCFIncGen
  BIRVectorIncGen
  )

target_link_libraries(bir-opt PRIVATE
  BIROptLib
  BIRSCF
  BIRVector
  )
