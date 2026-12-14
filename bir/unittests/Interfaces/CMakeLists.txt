add_bir_unittest(BIRInterfaceTests
  ControlFlowInterfacesTest.cpp
  SideEffectInterfacesTest.cpp

  DEPENDS
  BIRControlFlowInterfacesIncGen
  BIRSideEffectInterfacesIncGen
  )

target_link_libraries(BIRInterfaceTests PRIVATE
  BIRControlFlowInterfaces
  BIRIR
  BIRSideEffectInterfaces
  )
