llvm_add_library(BIRParser
  Lexer.cpp
  Parser.cpp
  Token.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Parser

  DEPENDS
  BIRBuiltinOpsIncGen

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
