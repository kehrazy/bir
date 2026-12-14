llvm_add_library(BIRRewrite
  FrozenRewritePatternSet.cpp
  PatternApplicator.cpp

  ADDITIONAL_HEADER_DIRS
  ${BIR_SOURCE_DIR}/include/bir/Rewrite

  LINK_COMPONENTS
  Support

  LINK_LIBS PUBLIC
  BIRIR
  )
