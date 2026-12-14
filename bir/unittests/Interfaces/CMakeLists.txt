set(LLVM_TARGET_DEFINITIONS TestOps.td)
bir_tablegen(TestOps.h.inc -gen-op-decls)
bir_tablegen(TestOps.cpp.inc -gen-op-defs)
add_private_tablegen_target(BIRTestOpsIncGen)

add_bir_unittest(BIRInterfaceTests
  ControlFlowInterfacesTest.cpp
  SideEffectInterfacesTest.cpp
  TestOps.cpp
  TestOpsTest.cpp

  DEPENDS
  BIRControlFlowInterfacesIncGen
  BIRSideEffectInterfacesIncGen
  BIRTestOpsIncGen
  )

target_link_libraries(BIRInterfaceTests PRIVATE
  BIRControlFlowInterfaces
  BIRIR
  BIRSideEffectInterfaces
  )
