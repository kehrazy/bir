add_bir_unittest(BIRInterfaceTests
  ControlFlowInterfacesTest.cpp

  DEPENDS
  BIRControlFlowInterfacesIncGen
  )

target_link_libraries(BIRInterfaceTests PRIVATE BIRControlFlowInterfaces BIRIR)
