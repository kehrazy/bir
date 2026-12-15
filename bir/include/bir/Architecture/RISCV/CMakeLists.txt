set(LLVM_TARGET_DEFINITIONS ISA.td)
bir_tablegen(RISCVEnums.h.inc -gen-enum-decls)
bir_tablegen(RISCVEnums.cpp.inc -gen-enum-defs)
bir_tablegen(RISCVExtensionInfo.cpp.inc -gen-riscv-isa)
add_public_tablegen_target(BIRRISCVEnumsIncGen)

set(BIR_RISCV_BASES "rv32i,rv32e,rv64i,rv64e" CACHE STRING
    "Comma-separated RISC-V base ISAs to decode")
set(BIR_RISCV_EXTENSIONS "m,c,zicond,zifencei,zicsr,zilx" CACHE STRING
    "Comma-separated RISC-V decoder extensions")
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
set(opcodes_dir "${BIR_SOURCE_DIR}/third-party/riscv-opcodes")
file(GLOB_RECURSE opcode_inputs CONFIGURE_DEPENDS
  "${opcodes_dir}/*.csv"
  "${opcodes_dir}/extensions/*"
  "${opcodes_dir}/src/riscv_opcodes/*.py")
set(generator "${BIR_SOURCE_DIR}/utils/gen-riscv.py")
add_custom_command(
  OUTPUT RISCVDecoder.inc
  COMMAND "${Python3_EXECUTABLE}" -B "${generator}"
          "--bases=${BIR_RISCV_BASES}" "--extensions=${BIR_RISCV_EXTENSIONS}"
          -o RISCVDecoder.inc
  DEPENDS "${generator}" ${opcode_inputs}
  VERBATIM)
add_custom_target(BIRRISCVDecoderGen DEPENDS RISCVDecoder.inc)

add_subdirectory(IL)
