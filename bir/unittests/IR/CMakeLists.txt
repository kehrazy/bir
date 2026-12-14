set(LLVM_TARGET_DEFINITIONS TestInterfaces.td)
bir_tablegen(TestInterfaces.h.inc -gen-object-interface-decls)
add_private_tablegen_target(BIRTestInterfacesIncGen)

add_bir_unittest(BIRIRTests
  ExpressionTest.cpp
  InstructionTest.cpp
  InterfaceTest.cpp
  ObjectTest.cpp
  TypesTest.cpp

  DEPENDS
  BIRTestInterfacesIncGen
  )

target_link_libraries(BIRIRTests PRIVATE BIRIR)
