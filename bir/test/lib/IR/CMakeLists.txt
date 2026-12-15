llvm_add_library(BIRTestIR
  TestUseListOrders.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
