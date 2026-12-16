// RUN: bir-tblgen -gen-attrdef-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-attrdef-defs %s | FileCheck %s --check-prefix=DEF

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

def TestAttrTrait : NativeAttrTrait<"TestAttrTrait"> {
  let cppIncludes = ["TestTraits.h"];
}

// DECL: #include "TestTraits.h"
// DECL-LABEL: class ShapeAttr : public ::bir::Attribute::AttrBase
// DECL: static ::bir::Attribute get(::bir::BIRContext *context, int64_t size);
// DECL: static ::bir::Attribute getChecked(
// DECL-SAME: ::bir::BIRContext *context, int64_t size);
// DECL: ::llvm::ArrayRef<int64_t> getDims() const;
// DEF-LABEL: struct ShapeAttrStorage : public ::bir::AttributeStorage
// DEF: allocator.copyInto(dims)
// DEF-LABEL: ::bir::Attribute ShapeAttr::get(::bir::BIRContext *context, int64_t size)
// DEF: return Base::get(context, ::llvm::ArrayRef<int64_t>(size));
// DEF-LABEL: ::bir::Attribute ShapeAttr::getChecked(
// DEF: return Base::getChecked(emitError, context, ::llvm::ArrayRef<int64_t>(size));
def Test_Shape : AttrDef<Test_Dialect, "Shape", [TestAttrTrait]> {
  let mnemonic = "shape";
  let parameters = (ins ArrayRefParameter<"int64_t">:$dims);
  let genVerifyDecl = 1;
  let builders = [
    AttrBuilder<(ins "int64_t":$size), [{
      return $_get($_ctxt, ::llvm::ArrayRef<int64_t>(size));
    }], "::bir::Attribute">
  ];
  let hasCustomAssemblyFormat = 1;
}

// DECL-LABEL: class TextAttr : public ::bir::Attribute::AttrBase
// DECL: ::llvm::StringRef getText() const;
// DEF-LABEL: struct TextAttrStorage : public ::bir::AttributeStorage
// DEF: static TextAttrStorage *construct(
// DEF-SAME: KeyTy &&tblgenKey);
// DEF-LABEL: ::llvm::StringRef TextAttr::getText() const
// DEF: return getImpl()->text;
def Test_Text : AttrDef<Test_Dialect, "Text"> {
  let mnemonic = "text";
  let parameters = (ins AttrParameter<"std::string", "", "::llvm::StringRef">:$text);
  let hasStorageCustomConstructor = 1;
  let hasCustomAssemblyFormat = 1;
}
