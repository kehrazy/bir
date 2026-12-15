llvm_add_library(BIRAnalysis
  ControlFlowGraph.cpp
  Dominance.cpp
  Stack.cpp
  SSA.cpp
  Storage.cpp
  ViewPrinter.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Analysis

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
