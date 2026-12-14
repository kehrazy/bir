set(LLVM_TARGET_DEFINITIONS ControlFlowInterfaces.td)
bir_tablegen(ControlFlowInterfaces.h.inc -gen-op-interface-decls)
bir_tablegen(ControlFlowInterfaces.cpp.inc -gen-op-interface-defs)
add_public_tablegen_target(BIRControlFlowInterfacesIncGen)
