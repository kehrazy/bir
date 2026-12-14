// RUN: bir-tblgen -gen-attrdef-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-attrdef-defs %s | FileCheck %s --check-prefix=DEF
// RUN: bir-tblgen -gen-typedef-decls %s | FileCheck %s --check-prefix=TYPE
// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=OP --implicit-check-not=mlir/IR

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

// DECL: #ifdef GET_ATTRDEF_CLASSES
// DEF: #ifdef GET_ATTRDEF_LIST
// DEF: ::test::IndexAttr
// DEF: ::test::UnitAttr

class TestAttr<string name> : AttrDef<Test_Dialect, name> {}

// DECL-LABEL: class IndexAttr : public ::bir::Attribute::AttrBase
// DECL: static IndexAttr get(::bir::BIRContext *context, unsigned index);
// DECL: static ::bir::Attribute parse(::bir::AsmParser &odsParser, ::bir::Type odsType);
// DECL: void print(::bir::AsmPrinter &odsPrinter) const;
// DECL: unsigned getIndex() const;
// DEF-LABEL: struct IndexAttrStorage : public ::bir::AttributeStorage
// DEF: using KeyTy = std::tuple<unsigned>;
// DEF: ::bir::AttributeStorageAllocator &allocator
// DEF-LABEL: IndexAttr IndexAttr::get(
// DEF: return Base::get(context, std::move(index));
// DEF-LABEL: unsigned IndexAttr::getIndex() const
// DEF: return getImpl()->index;
def Test_Index : TestAttr<"Index"> {
  let mnemonic = "index";
  let parameters = (ins "unsigned":$index);
  let hasCustomAssemblyFormat = 1;
}

// DECL-LABEL: class UnitAttr : public ::bir::Attribute::AttrBase
// DECL-SAME: UnitAttr, ::bir::Attribute, ::bir::AttributeStorage
// DECL: static constexpr ::llvm::StringLiteral getMnemonic()
// DECL: return {"unit"};
def Test_Unit : TestAttr<"Unit"> {
  let mnemonic = "unit";
}

// TYPE: #include "bir/IR/Types.h"
// TYPE-LABEL: class ObjectType : public ::bir::Type::TypeBase
// TYPE-SAME: ObjectType, ::bir::Type, ::bir::TypeStorage
def Test_Object : TypeDef<Test_Dialect, "Object"> {
  let mnemonic = "object";
}

// OP: #include "bir/IR/Attributes.h"
// OP-LABEL: class Annotated : public ::bir::Op<Annotated,
// OP: ::test::UnitAttr getMarkerAttr() const
def Test_Annotated : Op<Test_Dialect, "annotated"> {
  let arguments = (ins Test_Unit:$marker);
}
