llvm_add_library(BIRParser
  AttributeParser.cpp
  DialectSymbolParser.cpp
  Lexer.cpp
  LocationParser.cpp
  Parser.cpp
  Token.cpp
  TypeParser.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Parser

  DEPENDS
  BIRBuiltinOpsIncGen

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
