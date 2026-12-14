llvm_add_library(BIRParser
  AsmParserState.cpp
  AttributeParser.cpp
  DialectSymbolParser.cpp
  Lexer.cpp
  LocationParser.cpp
  Parser.cpp
  Token.cpp
  TypeParser.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/AsmParser
  ${BIR_SOURCE_DIR}/include/bir/Parser

  DEPENDS
  BIRBuiltinOpsIncGen
  BIRFlagInterfacesIncGen

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
