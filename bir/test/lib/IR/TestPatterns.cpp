//===- TestPatterns.cpp - Exercise pattern application --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/AsmState.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/InstructionGraphTraits.h"
#include "bir/IR/Verifier.h"
#include "bir/Rewrite/PatternApplicator.h"
#include "bir/Tools/bir-opt/BirOptMain.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/Support/CommandLine.h"

using namespace bir;
namespace cl = llvm::cl;

namespace {
cl::list<std::string>
    enablePatterns("test-enable-patterns", cl::Hidden, cl::CommaSeparated,
                   cl::desc("Enable test patterns by name or label"));
cl::list<std::string>
    disablePatterns("test-disable-patterns", cl::Hidden, cl::CommaSeparated,
                    cl::desc("Disable test patterns by name or label"));
cl::opt<bool> trace("test-rewrite-listener", cl::Hidden,
                    cl::desc("Print rewrite listener notifications"));

struct DoubleInput : OpRewritePattern<Add> {
  using Base::Base;

  void initialize() { setDebugName("test::DoubleInput"); }

  LogicalResult matchAndRewrite(Add op,
                                PatternRewriter &rewriter) const override {
    Value x = op.getLhs();
    if (x != op.getRhs() || x.getOwner() || !isa<IntegerType>(x.getType()))
      return rewriter.notifyMatchFailure(
          op, "expected the same integer input twice");
    if (!op->getAttrs().empty())
      return rewriter.notifyMatchFailure(op, "cannot discard attributes");
    auto one = Constant::create(rewriter, op.getLoc(), x.getType(), 1);
    rewriter.replaceOpWithNewOp<Shl>(op, x, one.getResult());
    return success();
  }
};

struct FoldIdempotentOr : OpRewritePattern<Or> {
  using Base::Base;

  void initialize() { setDebugName("test::FoldIdempotentOr"); }

  LogicalResult matchAndRewrite(Or op,
                                PatternRewriter &rewriter) const override {
    Value x = op.getLhs();
    // A standalone expression must still have a root after rewriting.
    if (op->use_empty() || x.getOwner() || x != op.getRhs() ||
        !op->getAttrs().empty())
      return failure();
    rewriter.replaceOp(op, ValueRange{x});
    return success();
  }
};

struct TestListener : RewriterBase::Listener {
  void notifyPatternBegin(const Pattern &pattern, Instruction *) override {
    llvm::errs() << "begin " << pattern.getDebugName() << '\n';
  }
  void notifyPatternEnd(const Pattern &pattern, LogicalResult status) override {
    llvm::errs() << (succeeded(status) ? "applied " : "skipped ")
                 << pattern.getDebugName() << '\n';
  }
  void notifyOperationModified(Instruction *op) override {
    llvm::errs() << "modified " << op->getName().getStringRef() << '\n';
  }
  void notifyOperationReplaced(Instruction *op,
                               ValueRange replacement) override {
    llvm::errs() << "replaced " << op->getName().getStringRef() << " with "
                 << replacement.size()
                 << (replacement.size() == 1 ? " value\n" : " values\n");
  }
  void notifyOperationErased(Instruction *op) override {
    llvm::errs() << "erased " << op->getName().getStringRef() << '\n';
  }
  void
  notifyMatchFailure(Location loc,
                     llvm::function_ref<void(Diagnostic &)> reason) override {
    Diagnostic diag(loc, DiagnosticSeverity::Remark);
    reason(diag);
    llvm::errs() << diag.str() << '\n';
  }
};
} // namespace

static LogicalResult applyPatterns(Block &block, const ParserConfig &config) {
  auto &context = *config.getContext();
  RewritePatternSet patterns(&context);
  patterns.addWithLabel<DoubleInput>({"test::Arithmetic"}, &context);
  patterns.addWithLabel<FoldIdempotentOr>({"test::Bitwise"}, &context);
  FrozenRewritePatternSet frozen(std::move(patterns), disablePatterns,
                                 enablePatterns);
  PatternApplicator applicator(frozen);
  applicator.applyDefaultCostModel();
  TestListener listener;
  RewriterBase::ForwardingListener forward(&listener);
  PatternRewriter rewriter(&context);
  if (trace)
    rewriter.setListener(&forward);

  // Snapshot the initial worklist. Each pattern only erases its own root,
  // and a replacement must not be revisited in this traversal.
  SmallVector<Instruction *> worklist;
  llvm::SmallPtrSet<Instruction *, 16> visited;
  for (Instruction &root : block)
    llvm::append_range(worklist, llvm::post_order_ext(&root, visited));
  for (Instruction *op : worklist) {
    rewriter.setInsertionPoint(op);
    (void)applicator.matchAndRewrite(op, rewriter);
  }
  for (Instruction &op : block)
    if (op.use_empty() && failed(verify(&op)))
      return failure();
  return success();
}

namespace test {
void registerTestPatterns() {
  registerBirOptPass("test-patterns", "Apply test patterns once in postorder",
                     applyPatterns);
}
} // namespace test
