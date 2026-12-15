set(LLVM_LINK_COMPONENTS
  Support
  TableGen
)

add_tablegen(bir-tblgen BIR
  DESTINATION "${BIR_TOOLS_INSTALL_DIR}"
  EXPORT BIR
  ArchitectureGen.cpp
  AttrOrTypeDefGen.cpp
  AttrOrTypeFormatGen.cpp
  CppGenUtilities.cpp
  EnumsGen.cpp
  ${MLIR_SOURCE_DIR}/tools/mlir-tblgen/FormatGen.cpp
  InterfaceGen.cpp
  OpDefinitionsGen.cpp
  OpFormatGen.cpp
  OpInterfacesGen.cpp
  RISCVGen.cpp
  bir-tblgen.cpp
  )

target_include_directories(bir-tblgen PRIVATE ${MLIR_SOURCE_DIR}/tools/mlir-tblgen)
target_link_libraries(bir-tblgen PRIVATE MLIRTblgenLib)
