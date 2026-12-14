find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
set(xed_source_dir ${CMAKE_CURRENT_SOURCE_DIR}/xed)
set(xed_gen_dir ${CMAKE_CURRENT_BINARY_DIR}/obj)
if(NOT EXISTS "${xed_source_dir}/mfile.py" OR
   NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/mbuild/mbuild/__init__.py")
  message(FATAL_ERROR "Initialize BIR's xed and mbuild submodules")
endif()

# Ask XED for the decoder tables only. The pinned release exits with status
# one after a successful just-gen, before compiling any C sources.
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1 PYTHONHASHSEED=0
          ${Python3_EXECUTABLE} ${xed_source_dir}/mfile.py
          --no-encoder --verbose=1 just-gen
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  OUTPUT_VARIABLE xed_log
  ERROR_VARIABLE xed_log
  RESULT_VARIABLE xed_status
  )
if(NOT xed_status EQUAL 0 AND NOT xed_log MATCHES "STOPPING.*after DECODE/ENCODE GENERATORS")
  message(FATAL_ERROR "XED table generation failed\n${xed_log}")
endif()

file(GLOB xed_sources CONFIGURE_DEPENDS
  ${xed_source_dir}/src/common/*.c
  ${xed_source_dir}/src/dec/*.c
  ${xed_gen_dir}/*.c
  )
# The AVX-512 configuration replaces the legacy operand interface.
list(REMOVE_ITEM xed_sources
  ${xed_source_dir}/src/common/xed-operand-values-interface-repl.c)
list(APPEND xed_sources
  ${xed_source_dir}/datafiles/avx512f/xed-operand-values-interface-uisa.c)

add_library(BIRXED STATIC ${xed_sources})
target_include_directories(BIRXED SYSTEM
  PUBLIC ${xed_source_dir}/include/public ${xed_gen_dir}
  PRIVATE ${xed_source_dir}/include/public/xed ${xed_source_dir}/include/private
          ${xed_gen_dir}/include-private
  )
if(MSVC)
  target_compile_options(BIRXED PRIVATE /FIxed-build-defines.h)
else()
  target_compile_options(BIRXED PRIVATE -include xed-build-defines.h)
endif()
set_target_properties(BIRXED PROPERTIES POSITION_INDEPENDENT_CODE ON)
