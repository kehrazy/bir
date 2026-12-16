// RUN: bir-tblgen -gen-typedef-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-typedef-defs %s | FileCheck %s --check-prefix=DEF
// RUN: bir-tblgen -gen-type-interface-decls %s | FileCheck %s --check-prefix=IFACE
// RUN: bir-tblgen -gen-type-interface-defs %s | FileCheck %s --check-prefix=MODEL
// RUN: bir-tblgen -gen-type-interface-docs %s | FileCheck %s --check-prefix=DOC

include "bir/IR/OpBase.td"

def Test_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::test";
}

def TestTypeTrait : NativeTypeTrait<"TestTypeTrait"> {
  let cppIncludes = ["TestTraits.h"];
}

// IFACE-LABEL: class ShapeInterface : public ::bir::TypeInterface
// IFACE: unsigned getRank() const;
// IFACE: return (::llvm::cast<ConcreteType>(tablegen_opaque_val)).getShape().front();
// MODEL-LABEL: test::ShapeInterface::getRank() const
// MODEL: return getImpl()->getRank(getImpl(), *this);
// DOC-LABEL: ## ShapeInterface
// DOC: unsigned getRank();
// DOC: The model must implement this method.
// DOC: unsigned getSize();
// DOC-NOT: The model must implement this method.
def TestShape : TypeInterface<"ShapeInterface"> {
  let cppNamespace = "::test";
  let methods = [
    InterfaceMethod<"Return the rank.", "unsigned", "getRank">,
    InterfaceMethod<"Return the element count.", "unsigned", "getSize",
                    (ins), [{}], [{ return 1; }]>,
    InterfaceMethod<"Return the first dimension.", "int64_t", "getFirst",
                    (ins), [{ return $_type.getShape().front(); }]>
  ];
}

// DECL: #include "TestTraits.h"
// DECL-LABEL: class ShapedType : public ::bir::Type::TypeBase
// DECL: using ::test::ShapeInterface::Trait<ShapedType>::getSize;
// DECL: static ShapedType get(::bir::BIRContext *context,
// DECL: static ShapedType get(::llvm::ArrayRef<int64_t> shape, ::bir::IntegerType elementType)
// DECL: static ShapedType getChecked(
// DECL: unsigned getRank() const
// DECL-NOT: int64_t getFirst(
// DEF-LABEL: ShapedType ShapedType::get(::llvm::ArrayRef<int64_t> shape,
// DEF: return Base::get(elementType.getContext(), shape.size(), shape, elementType);
// DEF-LABEL: ShapedType ShapedType::getChecked(
// DEF: return Base::getChecked(emitError, elementType.getContext(), shape.size(), shape, elementType);
// DEF-LABEL: ShapedType::verifyInvariantsImpl(
// DEF: failed to verify 'elementType': bit string
// DEF: count == shape.size()
// DEF: count must match rank
// DEF-LABEL: ShapedType::verifyInvariants(
// DEF: verifyInvariantsImpl(emitError, count, shape, elementType)
// DEF: verify(emitError, count, shape, elementType)
def Test_Shaped : TypeDef<Test_Dialect, "Shaped", [
    TestTypeTrait, DeclareTypeInterfaceMethods<TestShape>,
    PredTypeTrait<"count must match rank", CPred<"$count == $shape.size()">>]> {
  let mnemonic = "shaped";
  let parameters = (ins "unsigned":$count, ArrayRefParameter<"int64_t">:$shape,
                        AnyBits:$elementType);
  let genVerifyDecl = 1;
  let builders = [
    TypeBuilderWithInferredContext<(ins "::llvm::ArrayRef<int64_t>":$shape,
                                      "::bir::IntegerType":$elementType), [{
      return $_get(elementType.getContext(), shape.size(), shape, elementType);
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
}
