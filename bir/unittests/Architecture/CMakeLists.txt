add_bir_unittest(BIRArchitectureTests
  X86Test.cpp

  DEPENDS
  BIRX86IncGen
  )

target_link_libraries(BIRArchitectureTests PRIVATE
  BIRIR
  BIRX86
  )
