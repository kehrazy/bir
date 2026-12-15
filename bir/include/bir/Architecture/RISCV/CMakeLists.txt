set(LLVM_TARGET_DEFINITIONS ISA.td)
bir_tablegen(RISCVEnums.h.inc -gen-enum-decls)
bir_tablegen(RISCVEnums.cpp.inc -gen-enum-defs)
bir_tablegen(RISCVExtensionInfo.cpp.inc -gen-riscv-isa)
bir_tablegen(RISCVExtensions.txt -gen-riscv-extension-deps)
add_public_tablegen_target(BIRRISCVEnumsIncGen)

set(BIR_RISCV_BASES "rv32i,rv32e,rv64i,rv64e" CACHE STRING
    "Comma-separated RISC-V base ISAs to decode")
set(BIR_RISCV_EXTENSIONS "all" CACHE STRING
    "Comma-separated RISC-V decoder extensions")
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
set(opcodes_dir "${BIR_SOURCE_DIR}/third-party/riscv-opcodes")
file(GLOB_RECURSE opcode_inputs CONFIGURE_DEPENDS
  "${opcodes_dir}/*.csv"
  "${opcodes_dir}/extensions/*"
  "${opcodes_dir}/src/riscv_opcodes/*.py")
set(generator "${BIR_SOURCE_DIR}/utils/gen-riscv.py")
set(BIR_RISCV_OP_GROUPS
  Atomic Float FloatConvert Packed PackedPair PackedWide PackedWord
  ScalarCrypto System Tile VectorCrypto VectorFixed VectorFP VectorInteger
  VectorMemory)
set(source_dir "${BIR_BINARY_DIR}/lib/Architecture/RISCV/IL")
set(riscv_outputs RISCVDecoder.inc)
foreach(group IN LISTS BIR_RISCV_OP_GROUPS)
  list(APPEND riscv_outputs "IL/${group}.td")
  list(APPEND riscv_sources "${source_dir}/${group}.cpp")
endforeach()
add_custom_command(
  OUTPUT ${riscv_outputs} ${riscv_sources}
  COMMAND "${Python3_EXECUTABLE}" -B "${generator}"
          "--bases=${BIR_RISCV_BASES}" "--extensions=${BIR_RISCV_EXTENSIONS}"
          --dependencies=RISCVExtensions.txt "--source-dir=${source_dir}"
          -o RISCVDecoder.inc
  DEPENDS RISCVExtensions.txt "${generator}" ${opcode_inputs}
  VERBATIM)
add_custom_target(BIRRISCVDecoderGen
  DEPENDS ${riscv_outputs} ${riscv_sources}
  SOURCES ${riscv_sources})

add_subdirectory(IL)
