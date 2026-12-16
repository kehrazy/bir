// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s --check-prefix=DEF

include "bir/IR/OpBase.td"

// DECL-LABEL: class Branch : public ::bir::Op<Branch,
// DECL: ::bir::Region &getThenRegion() const
// DECL-NEXT: return getInstruction()->getRegion(0);
// DECL: ::bir::Region &getElseRegion() const
// DECL-NEXT: return getInstruction()->getRegion(1);
// DEF-LABEL: void Branch::build
// DEF: odsState.addRegion();
// DEF-NEXT: odsState.addRegion();
// DEF-LABEL: ::llvm::LogicalResult Branch::verifyInvariantsImpl
// DEF: getInstruction()->getNumRegions() != 2
// DEF: ::llvm::hasNItems(getInstruction()->getRegion(0), 1)
// DEF: ::llvm::hasNItemsOrLess(getInstruction()->getRegion(1), 1)
def Test_Branch : BIR_Op<"branch"> {
  let regions = (region SizedRegion<1>:$thenRegion,
                        MaxSizedRegion<1>:$elseRegion);
}
