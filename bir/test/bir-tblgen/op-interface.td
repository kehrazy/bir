// RUN: bir-tblgen -gen-op-interface-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-interface-defs %s | FileCheck %s --check-prefix=DEF
// RUN: bir-tblgen -gen-op-interface-docs %s | FileCheck %s --check-prefix=DOC

include "bir/IR/Interface.td"

// DECL-LABEL: class CostInterface : public ::bir::OpInterface
// DECL: unsigned getCost(unsigned count)
// DECL: static unsigned getLatency(::bir::InstructionName
// DECL: return {{.*}}getNumOperands()
// DECL: verifyTrait(::bir::Instruction *insn)
// DECL: return ::llvm::success(insn->getNumResults() == 1)
// DEF-LABEL: test::CostInterface::getCost
// DEF: getInstruction(), count
// DEF: test::CostInterface::getLatency(::bir::InstructionName
// DOC-LABEL: ## CostInterface
// DOC: unsigned getCost(unsigned count)
def Cost : OpInterface<"CostInterface"> {
  let cppNamespace = "::test";
  let verify = [{
    return ::llvm::success($_insn->getNumResults() == 1);
  }];
  let methods = [
    InterfaceMethod<"Return the cost of a sequence.", "unsigned", "getCost",
                    (ins "unsigned":$count), [{}], [{
      return $_insn->getNumOperands() * count;
    }]>,
    StaticInterfaceMethod<"Return the latency.", "unsigned", "getLatency">
  ];
}
