cmake_minimum_required(VERSION 3.31.0)
set(LLVM_SUBPROJECT_TITLE "BIR")

include(TableGen)
include(cmake/modules/AddBIR.cmake)

set(BIR_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(BIR_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR})
set(BIR_TOOLS_INSTALL_DIR "${CMAKE_INSTALL_BINDIR}" CACHE PATH
    "Path for BIR tools")

get_target_property(MLIR_SOURCE_DIR mlir-headers SOURCE_DIR)
include_directories(${MLIR_SOURCE_DIR}/include)
include_directories(${BIR_SOURCE_DIR}/include)
include_directories(${BIR_BINARY_DIR}/include)

add_subdirectory(tools/bir-tblgen)
add_subdirectory(include/bir)
add_subdirectory(third-party)
add_subdirectory(lib)
if(LLVM_INCLUDE_TESTS)
  add_subdirectory(lib/Bindings/Python)
  add_subdirectory(test/lib/Dialect/Test)
  add_subdirectory(test/lib/IR)
endif()
add_subdirectory(tools/bir-lift)
add_subdirectory(tools/bir-opt)

if(LLVM_INCLUDE_TESTS)
  add_subdirectory(unittests)
  add_subdirectory(test)
endif()
