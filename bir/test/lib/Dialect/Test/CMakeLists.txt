set(LLVM_TARGET_DEFINITIONS TestOps.td)
bir_tablegen(TestOps.h.inc -gen-op-decls)
bir_tablegen(TestOps.cpp.inc -gen-op-defs)
add_private_tablegen_target(BIRTestDialectIncGen)

llvm_add_library(BIRTestDialect
  TestDialect.cpp

  DEPENDS
  BIRTestDialectIncGen

  LINK_LIBS PUBLIC
  BIRIR
  )
target_include_directories(BIRTestDialect PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
