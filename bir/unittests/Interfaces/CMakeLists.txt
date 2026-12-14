set(LLVM_TARGET_DEFINITIONS TestOps.td)
bir_tablegen(TestAttributes.h.inc -gen-attrdef-decls)
bir_tablegen(TestAttributes.cpp.inc -gen-attrdef-defs)
bir_tablegen(TestOps.h.inc -gen-op-decls)
bir_tablegen(TestOps.cpp.inc -gen-op-defs)
add_private_tablegen_target(BIRTestOpsIncGen)

add_bir_unittest(BIRInterfaceTests
  ControlFlowInterfacesTest.cpp
  FlagInterfacesTest.cpp
  SideEffectInterfacesTest.cpp
  TestOps.cpp
  TestOpsTest.cpp

  DEPENDS
  BIRControlFlowInterfacesIncGen
  BIRFlagInterfacesIncGen
  BIRSideEffectInterfacesIncGen
  BIRTestOpsIncGen
  )

target_link_libraries(BIRInterfaceTests PRIVATE
  BIRControlFlowInterfaces
  BIRFlagInterfaces
  BIRIR
  BIRRewrite
  BIRSideEffectInterfaces
  )
