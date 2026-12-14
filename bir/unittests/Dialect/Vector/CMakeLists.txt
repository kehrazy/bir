add_bir_unittest(BIRVectorTests
  VectorOpsTest.cpp

  DEPENDS
  BIRBuiltinOpsIncGen
  BIRVectorIncGen
  )

target_link_libraries(BIRVectorTests PRIVATE BIRVector)
