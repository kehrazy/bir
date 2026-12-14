set(LLVM_LINK_COMPONENTS
  Support
  TableGen
)

add_tablegen(bir-tblgen BIR
  DESTINATION "${BIR_TOOLS_INSTALL_DIR}"
  EXPORT BIR
  AttrOrTypeDefGen.cpp
  CppGenUtilities.cpp
  InterfaceGen.cpp
  OpDefinitionsGen.cpp
  OpInterfacesGen.cpp
  bir-tblgen.cpp
  )

target_link_libraries(bir-tblgen PRIVATE MLIRTblgenLib)
