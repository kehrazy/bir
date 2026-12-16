// RUN: not bir-tblgen -gen-attrdef-decls -DAPINT %s 2>&1 | FileCheck %s --check-prefix=APINT
// RUN: not bir-tblgen -gen-attrdef-decls -DFORMAT %s 2>&1 | FileCheck %s --check-prefix=FORMAT
// RUN: not bir-tblgen -gen-attrdef-decls -DUNNAMED %s 2>&1 | FileCheck %s --check-prefix=UNNAMED

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
}

#ifdef APINT
// APINT: error: Using a raw APInt parameter without a custom comparator
def RawAPIntAttr : AttrDef<Test_Dialect, "RawAPInt"> {
  let mnemonic = "invalid";
  let hasCustomAssemblyFormat = 1;
  let parameters = (ins "APInt":$value);
}
#endif

#ifdef FORMAT
// FORMAT: error: cannot specify both 'assemblyFormat' and 'hasCustomAssemblyFormat'
def CustomAttr : AttrDef<Test_Dialect, "Custom"> {
  let mnemonic = "custom";
  let assemblyFormat = "`custom`";
  let hasCustomAssemblyFormat = 1;
}
#endif

#ifdef UNNAMED
// UNNAMED: error: all parameters must have a name
def UnnamedAttr : AttrDef<Test_Dialect, "Unnamed"> {
  let mnemonic = "invalid";
  let hasCustomAssemblyFormat = 1;
  let parameters = (ins "int");
}
#endif
