// RUN: bir-tblgen -gen-attr-interface-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-attr-interface-defs %s | FileCheck %s --check-prefix=DEF
// RUN: bir-tblgen -gen-attr-interface-docs %s | FileCheck %s --check-prefix=DOC

include "bir/IR/Interface.td"

// DECL-LABEL: class WidthInterface : public ::bir::AttributeInterface
// DECL: unsigned getWidth() const
// DECL: ::llvm::cast<ConcreteAttr>(tablegen_opaque_val)
// DEF-LABEL: test::WidthInterface::getWidth() const
// DEF: getImpl(), *this
// DOC-LABEL: ## WidthInterface
// DOC: unsigned getWidth()
def Width : AttrInterface<"WidthInterface"> {
  let cppNamespace = "::test";
  let methods = [
    InterfaceMethod<"Return the width in bits.", "unsigned", "getWidth",
                    (ins), [{ return $_attr.getType().getWidth(); }]>
  ];
}
