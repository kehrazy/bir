set(LLVM_TARGET_DEFINITIONS ControlFlowInterfaces.td)
bir_tablegen(ControlFlowInterfaces.h.inc -gen-op-interface-decls)
bir_tablegen(ControlFlowInterfaces.cpp.inc -gen-op-interface-defs)
add_public_tablegen_target(BIRControlFlowInterfacesIncGen)

set(LLVM_TARGET_DEFINITIONS FlagInterfaces.td)
bir_tablegen(FlagInterfaces.h.inc -gen-attr-interface-decls)
bir_tablegen(FlagInterfaces.cpp.inc -gen-attr-interface-defs)
add_public_tablegen_target(BIRFlagInterfacesIncGen)

set(LLVM_TARGET_DEFINITIONS SideEffectInterfaces.td)
bir_tablegen(SideEffectInterfaces.h.inc -gen-op-interface-decls)
bir_tablegen(SideEffectInterfaces.cpp.inc -gen-op-interface-defs)
add_public_tablegen_target(BIRSideEffectInterfacesIncGen)
