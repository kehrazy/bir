// RUN: bir-tblgen -gen-op-interface-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=OP

include "bir/IR/OpBase.td"

def TestDialect : Dialect {
  let name = "test";
}

// DECL: static unsigned shared_getArity(
// DECL: constexpr Model() : Concept{Concept::shared_getArity,
// DECL-LABEL: class TestInterface : public
// DECL: bool canFold() { return (*this).isCheap(); }
// DECL: return odsInterfaceInstance.isEnabled();
// DECL-LABEL: struct TestInterfaceTrait : public
// DECL: static bool isAlwaysEnabled() { return false; }
// DECL: bool canFold() { return (*static_cast<ConcreteOp *>(this)).isCheap(); }
// DECL: Concept::shared_getArity(
// DECL-NEXT: return tablegen_opaque_val->getNumOperands();
def TestInterface : OpInterface<"TestInterface"> {
  let cppNamespace = "::test";
  let methods = [
    InterfaceMethod<"", "unsigned", "getArity", (ins),
                    [{ return $_raw_insn->getNumOperands(); }]>,
    InterfaceMethod<"", "bool", "isCheap", (ins), [{}],
                    [{ return true; }]>,
    InterfaceMethod<"", "int", "getCost", (ins "int":$scale)>,
    StaticInterfaceMethod<"", "bool", "isEnabled">
  ];

  let extraTraitClassDeclaration = [{
    static bool isAlwaysEnabled() { return false; }
  }];
  let extraSharedClassDeclaration = [{
    bool canFold() { return $_insn.isCheap(); }
  }];
  let extraClassOf = [{ return $_insn.isEnabled(); }];
}

// OP-LABEL: class DefaultOp : public
// OP: using ::test::TestInterface::Trait<DefaultOp>::isCheap;
// OP: int getCost(int scale);
// OP: static bool isEnabled();
def DefaultOp : Op<TestDialect, "default",
                   [DeclareOpInterfaceMethods<TestInterface>]>;

// OP-LABEL: class OverrideOp : public
// OP-NOT: using ::test::TestInterface::Trait<OverrideOp>::isCheap;
// OP: bool isCheap();
// OP: int getCost(int scale);
// OP: static bool isEnabled();
def OverrideOp : Op<TestDialect, "override",
                    [DeclareOpInterfaceMethods<TestInterface, ["isCheap"]>]>;
