//===- TestAnalysis.cpp - Check analysis views ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/IR/Architecture.h"
#include "bir/IR/AsmState.h"
#include "bir/Interfaces/ArchitectureInterfaces.h"
#include "bir/Tools/bir-opt/BirOptMain.h"
#include "llvm/ADT/DepthFirstIterator.h"
#include "llvm/ADT/SmallPtrSet.h"

using namespace bir;

namespace {
class Stackless : public Architecture {
public:
  MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(Stackless)
  explicit Stackless(BIRContext *context)
      : Architecture("stackless", context, TypeID::get<Stackless>()) {}
};
} // namespace

static LogicalResult checkAnalysis(Block &block, const ParserConfig &config,
                                   bool printMIL) {
  auto &context = *config.getContext();
  auto architectures = config.getArchitectures();
  Architecture *arch = architectures.size() == 1
                           ? architectures.front()
                           : context.getOrLoadArchitecture<Stackless>();

  SmallVector<Instruction *> statements;
  for (Instruction &op : block)
    if (op.use_empty())
      statements.push_back(&op);
  ControlFlowGraph graph(statements);
  DominatorTree tree(graph);
  // Check forward reachability against both the dominator tree and
  // reverse traversal. Unreachable blocks remain visible in nodes().
  llvm::SmallPtrSet<const CFGBlock *, 8> reachable;
  if (!graph.empty()) {
    const CFGBlock *entry = &graph.front();
    for (auto *node : llvm::depth_first(entry))
      reachable.insert(node);
  }
  for (auto *node : llvm::nodes(&graph)) {
    if (reachable.contains(node) != (tree.getNode(node) != nullptr) ||
        reachable.contains(node) !=
            llvm::is_contained(llvm::inverse_depth_first(node), &graph.front()))
      return emitError(UnknownLoc::get(&context), "inconsistent reachability");
  }
  auto &os = llvm::errs();
  {
    SSAInfo info(graph, tree, arch->getAsObject());
    if (!printMIL)
      info.print(os);
    MILInfo mil(info);
    if (printMIL)
      mil.print(os);
    if (&mil.getSSA() != &info ||
        bool(mil.getStack()) != isa<HasStackInterface>(arch->getAsObject()))
      return emitError(UnknownLoc::get(&context), "invalid MIL view");
    for (const Variable &var : mil.getVariables()) {
      if (var.expression &&
          var.type.type != mil.getTypes().getType(var.expression).type)
        return emitError(UnknownLoc::get(&context),
                         "inconsistent temporary type");
      if (var.definition && mil.getVariable(var.definition) != &var)
        return emitError(UnknownLoc::get(&context),
                         "inconsistent variable identity");
    }
    for (auto &cfgBlock : graph) {
      for (auto *statement : cfgBlock.getInstructions()) {
        for (auto *op : info.getStorage().getExpressions(statement)) {
          auto view = op->getMIL();
          if (!view || view.getIL() != op || view.getSSA().getIL() != op ||
              &view.getSSA().getMIL().getInfo() != &mil ||
              view.getSSA().getStatement() != statement)
            return op->emitOpError("analysis lost the original instruction");
          unsigned inputs = 0, outputs = 0;
          for (const SSAAccess &access : view.getAccesses()) {
            if (access.access.getOwner() != op ||
                (access.input &&
                 view.getSSA().getOpOperands()[inputs++].getAccess() !=
                     &access) ||
                (access.output &&
                 &view.getSSA().getResult(outputs++).getAccess() != &access))
              return op->emitOpError("invalid effect provenance");
          }
          if (inputs != view.getSSA().getNumOperands() ||
              outputs != view.getSSA().getNumResults())
            return op->emitOpError("missing storage effect");
          for (auto [i, result] : llvm::enumerate(op->getResults()))
            if (view.getTemporary(i) != mil.getTemporary(result))
              return op->emitOpError("invalid temporary binding");
          for (auto result : view.getSSA().getResults()) {
            auto *var = view.getResult(result.getResultNumber());
            if (result.isMemory()) {
              if (var != mil.getLocal(result.getAccess().access.getReference()))
                return op->emitOpError("invalid local result");
            } else if (var && (var->definition != result ||
                               var->type.type != result.getType()))
              return op->emitOpError("invalid result binding");
          }
          for (auto [i, operand] :
               llvm::enumerate(view.getSSA().getOpOperands())) {
            auto *expected = mil.getVariable(operand.get());
            const auto &access = operand.getAccess()->access;
            if (operand.get().isMemory() &&
                access.getKind() == StorageAccess::Read)
              expected = mil.getLocal(access.getReference());
            if (view.getOperand(i) != expected)
              return op->emitOpError("invalid operand binding");
          }
        }
      }
    }
    for (SSAValue value : info.getDefinitions()) {
      auto web = mil.getWeb(value);
      if (value.isMemory() || value.isClobber() ||
          (value.isLiveIn() && value.use_empty())) {
        if (!web.empty())
          return emitError(UnknownLoc::get(&context),
                           "unexpected variable web");
      } else if (!llvm::is_contained(web, value)) {
        return emitError(UnknownLoc::get(&context), "missing variable web");
      } else if (isa<SSABlockArgument>(value)) {
        SmallVector<unsigned> versions;
        for (auto member : web) {
          if (member.getStorage() != value.getStorage() ||
              mil.getWeb(member).begin() != web.begin())
            return emitError(UnknownLoc::get(&context),
                             "inconsistent variable web");
          versions.push_back(member.getVersion());
        }
        llvm::sort(versions);
        os << "web " << value.getStorage().getName() << '.'
           << value.getVersion() << " = ";
        llvm::interleaveComma(versions, os);
        os << '\n';
      }
      if (value.use_empty() != (value.use_begin() == value.use_end()))
        return emitError(UnknownLoc::get(&context), "inconsistent use range");
      if (value.use_empty())
        continue;
      os << (value.isMemory() ? StringRef("mem") : value.getStorage().getName())
         << '.' << value.getVersion();
      if (auto result = dyn_cast<SSAOpResult>(value)) {
        auto *owner = result.getOwner();
        auto view = owner->getSSA();
        if (view.getIL() != owner ||
            result.getResultNumber() >= view.getNumResults() ||
            view.getResult(result.getResultNumber()) != value ||
            view.getBlock() != graph.getBlock(view.getStatement()))
          return owner->emitOpError("invalid SSA result");
        os << " result #" << result.getResultNumber();
      } else if (auto arg = dyn_cast<SSABlockArgument>(value)) {
        if (arg.getArgNumber() >= arg.getOwner()->getNumArguments() ||
            arg.getOwner()->getArgument(arg.getArgNumber()) != arg)
          return emitError(UnknownLoc::get(&context), "invalid block argument");
        os << " argument #" << arg.getArgNumber();
      }
      os << (value.hasOneUse() ? " one use" : " multiple uses");
      for (Instruction *user : value.getUsers())
        os << ' ' << user->getName().getStringRef();
      os << '\n';
      for (auto &use : value.getUses()) {
        unsigned number = use.getOperandNumber();
        if (auto arg = use.getArgument()) {
          if (use.getAccess() ||
              info.getSuccessorOperands(use.getPredecessor(),
                                        arg.getOwner())[number] != value)
            return emitError(UnknownLoc::get(&context), "invalid edge operand");
          continue;
        }
        auto *owner = use.getOwner();
        auto view = owner->getSSA();
        if (view.getOperand(number) != value ||
            view.getOperands().drop_front(number).front() != value ||
            view.getOperands().size() != view.getNumOperands() ||
            *std::next(view.getOperands().getTypes().begin(), number) !=
                value.getType() ||
            &view.getOpOperands()[number] != &use ||
            !llvm::is_contained(view.getOperands(), value))
          return owner->emitOpError("invalid SSA use");
      }
    }
  }
  for (auto &cfgBlock : graph)
    if (cfgBlock.getNumArguments())
      return emitError(UnknownLoc::get(&context), "stale block argument");
  for (auto *statement : statements)
    if (statement->getSSA() || statement->getMIL())
      return statement->emitOpError("stale SSA view");
  return success();
}

namespace test {
void registerAnalysisTestPasses() {
  registerBirOptPass("test-ssa", "Check SSA ownership and use lists",
                     [](Block &block, const ParserConfig &config) {
                       return checkAnalysis(block, config, false);
                     });
  registerBirOptPass("test-mil", "Check MIL bindings",
                     [](Block &block, const ParserConfig &config) {
                       return checkAnalysis(block, config, true);
                     });
}
} // namespace test
