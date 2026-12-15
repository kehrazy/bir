set(LLVM_TARGET_DEFINITIONS TestOps.td)
bir_tablegen(TestEnums.h.inc -gen-enum-decls)
bir_tablegen(TestEnums.cpp.inc -gen-enum-defs)
bir_tablegen(TestOps.h.inc -gen-op-decls)
bir_tablegen(TestOps.cpp.inc -gen-op-defs)
bir_tablegen(TestAttributes.h.inc -gen-attrdef-decls)
bir_tablegen(TestAttributes.cpp.inc -gen-attrdef-defs)
bir_tablegen(TestTypes.h.inc -gen-typedef-decls)
bir_tablegen(TestTypes.cpp.inc -gen-typedef-defs)
add_private_tablegen_target(BIRTestDialectIncGen)

llvm_add_library(BIRTestDialect
  TestCodeCompletion.cpp
  TestDialect.cpp

  LINK_COMPONENTS
  Support

  DEPENDS
  BIRTestDialectIncGen

  LINK_LIBS PUBLIC
  BIRIR
  BIRParser
  )
target_include_directories(BIRTestDialect PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
