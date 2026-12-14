set(LLVM_TARGET_DEFINITIONS TestInterfaces.td)
bir_tablegen(TestInterfaces.h.inc -gen-object-interface-decls)
bir_tablegen(TestTypeInterfaces.h.inc -gen-type-interface-decls)
bir_tablegen(TestTypeInterfaces.cpp.inc -gen-type-interface-defs)
add_private_tablegen_target(BIRTestInterfacesIncGen)

add_bir_unittest(BIRIRTests
  ArchitectureTest.cpp
  AsmPrinterTest.cpp
  AttributeTest.cpp
  BuiltinOpsTest.cpp
  Diagnostic.cpp
  IRMapping.cpp
  InstructionGraphTraitsTest.cpp
  InstructionTest.cpp
  InterfaceTest.cpp
  ObjectTest.cpp
  OpPropertiesTest.cpp
  PatternMatchTest.cpp
  TypesTest.cpp
  ValueTest.cpp

  DEPENDS
  BIRBuiltinOpsIncGen
  BIROpAsmInterfaceIncGen
  BIRTestInterfacesIncGen
  )

target_link_libraries(BIRIRTests PRIVATE BIRIR)
