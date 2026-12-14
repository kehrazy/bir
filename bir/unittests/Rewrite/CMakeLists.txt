add_bir_unittest(BIRRewriteTests
  PatternBenefit.cpp
  )

target_link_libraries(BIRRewriteTests PRIVATE BIRIR BIRRewrite)
