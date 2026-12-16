set(BIR_TOOLS_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})

configure_lit_site_cfg(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  MAIN_CONFIG
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.cfg.py
  PATHS
  "BIR_BINARY_DIR"
  "BIR_SOURCE_DIR"
  "BIR_TOOLS_DIR"
  "LLVM_TOOLS_DIR"
  "MLIR_SOURCE_DIR"
  )

configure_lit_site_cfg(
  ${CMAKE_CURRENT_SOURCE_DIR}/Unit/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/Unit/lit.site.cfg.py
  MAIN_CONFIG
  ${CMAKE_CURRENT_SOURCE_DIR}/Unit/lit.cfg.py
  PATHS
  "LLVM_TOOLS_DIR"
  "BIR_BINARY_DIR"
  "BIR_SOURCE_DIR"
  )

set(BIR_TEST_DEPENDS
  _bir
  BIRUnitTests
  FileCheck count not
  bir-lift
  bir-opt
  bir-tblgen
  )

add_lit_testsuite(check-bir "Running the BIR regression tests"
  ${CMAKE_CURRENT_BINARY_DIR}
  DEPENDS ${BIR_TEST_DEPENDS}
  )
set_target_properties(check-bir PROPERTIES FOLDER "BIR/Tests")
add_lit_testsuites(BIR ${CMAKE_CURRENT_SOURCE_DIR} DEPENDS ${BIR_TEST_DEPENDS})
