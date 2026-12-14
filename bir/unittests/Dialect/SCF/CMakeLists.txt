add_bir_unittest(BIRSCFTests
  SCFOpsTest.cpp

  DEPENDS
  BIRBuiltinOpsIncGen
  BIRSCFIncGen
  )

target_link_libraries(BIRSCFTests PRIVATE BIRSCF)
