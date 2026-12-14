set(LLVM_TARGET_DEFINITIONS OpAsmInterface.td)
bir_tablegen(OpAsmInterface.h.inc -gen-op-interface-decls)
bir_tablegen(OpAsmInterface.cpp.inc -gen-op-interface-defs)
add_public_tablegen_target(BIROpAsmInterfaceIncGen)

set(LLVM_TARGET_DEFINITIONS BuiltinTypes.td)
bir_tablegen(BuiltinTypes.h.inc -gen-typedef-decls)
bir_tablegen(BuiltinTypes.cpp.inc -gen-typedef-defs)
add_public_tablegen_target(BIRBuiltinTypesIncGen)

set(LLVM_TARGET_DEFINITIONS BuiltinOps.td)
bir_tablegen(BuiltinOps.h.inc -gen-op-decls)
bir_tablegen(BuiltinOps.cpp.inc -gen-op-defs)
add_public_tablegen_target(BIRBuiltinOpsIncGen)
