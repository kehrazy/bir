llvm_add_library(BIRTestIR
  TestPatterns.cpp
  TestUseListOrders.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  BIRRewrite
  )
