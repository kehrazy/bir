// RUN: not bir-tblgen -gen-typedef-decls %s 2>&1 | FileCheck %s --check-prefix=MULTI
// RUN: bir-tblgen -gen-typedef-decls -typedefs-dialect=first %s | FileCheck %s --check-prefix=DECL --implicit-check-not=OtherType
// RUN: bir-tblgen -gen-typedef-defs -typedefs-dialect=first %s | FileCheck %s --check-prefix=DEF --implicit-check-not=OtherType
// RUN: bir-tblgen -gen-typedef-decls -typedefs-dialect=second %s | FileCheck %s --check-prefix=OTHER --implicit-check-not=WordType

include "bir/IR/OpBase.td"

// MULTI: error: defs belonging to more than one dialect
def First : Dialect {
  let name = "first";
  let cppNamespace = "::first";
}

def Second : Dialect {
  let name = "second";
  let cppNamespace = "::second";
}

def Sized : NativeTypeTrait<"Sized", [{
  unsigned getSizeInBytes() const;
}], [{
  unsigned $cppClass::getSizeInBytes() const { return getWidth() / 8; }
}]>;

// DECL-LABEL: class WordType : public ::bir::Type::TypeBase<WordType, ::first::BaseType,
// DECL: unsigned getSizeInBytes() const;
// DECL: unsigned getWidth() const;
// DEF-LABEL: unsigned WordType::getSizeInBytes() const
// DEF: return getWidth() / 8;
// DEF-LABEL: unsigned WordType::getWidth() const
// DEF: return 32;
def Word : TypeDef<First, "Word", [Sized], "::first::BaseType"> {
  let mnemonic = "word";
  let assemblyFormat = "";
  let extraClassDeclaration = [{
    unsigned getWidth() const;
  }];
  let extraClassDefinition = [{
    unsigned $cppClass::getWidth() const { return 32; }
  }];
}

// OTHER: class OtherType : public ::bir::Type::TypeBase
def Other : TypeDef<Second, "Other"> {
  let mnemonic = "other";
  let assemblyFormat = "";
}
