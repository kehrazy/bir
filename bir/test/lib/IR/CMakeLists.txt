llvm_add_library(BIRTestIR
  TestAnalysis.cpp
  TestPatterns.cpp
  TestUseListOrders.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRAnalysis
  BIRIR
  BIROptLib
  BIRRewrite
  )
