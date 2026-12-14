add_custom_target(BIRUnitTests)
set_target_properties(BIRUnitTests PROPERTIES FOLDER "BIR/Tests")

function(add_bir_unittest test_dirname)
  add_unittest(BIRUnitTests ${test_dirname} ${ARGN})
endfunction()

add_subdirectory(Dialect)
add_subdirectory(Architecture)
add_subdirectory(Interfaces)
add_subdirectory(IR)
add_subdirectory(Parser)
add_subdirectory(Rewrite)
