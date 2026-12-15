llvm_add_library(BIRAnalysis
  ControlFlowGraph.cpp
  Dominance.cpp
  MIL.cpp
  SSA.cpp
  Stack.cpp
  Storage.cpp
  TypeInference.cpp
  ViewPrinter.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Analysis

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
