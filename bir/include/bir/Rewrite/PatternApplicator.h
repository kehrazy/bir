//===- PatternApplicator.h - Apply rewrite patterns -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_REWRITE_PATTERNAPPLICATOR_H
#define BIR_REWRITE_PATTERNAPPLICATOR_H

#include "bir/Rewrite/FrozenRewritePatternSet.h"

namespace bir {
/// This class manages the application of a group of rewrite patterns, with a
/// user-provided cost model.
class PatternApplicator {
public:
  /// The cost model dynamically assigns a PatternBenefit to a particular
  /// pattern. Users can query contained patterns and pass analysis results to
  /// applyCostModel. Patterns to be discarded should have a benefit of
  /// `impossibleToMatch`.
  using CostModel = llvm::function_ref<PatternBenefit(const Pattern &)>;

  explicit PatternApplicator(const FrozenRewritePatternSet &frozenPatternList);
  ~PatternApplicator();

  /// Attempt to match and rewrite the given op with any pattern, allowing a
  /// predicate to decide if a pattern can be applied or not, and hooks for if
  /// the pattern match was a success or failure.
  ///
  /// `canApply` may skip a candidate. `onFailure` can clean up after a
  /// failed match. If `onSuccess` rejects a match, the caller must restore
  /// the IR before trying another candidate.
  LogicalResult matchAndRewrite(
      Instruction *op, PatternRewriter &rewriter,
      llvm::function_ref<bool(const Pattern &)> canApply = {},
      llvm::function_ref<void(const Pattern &)> onFailure = {},
      llvm::function_ref<LogicalResult(const Pattern &)> onSuccess = {});

  /// Apply a cost model to the patterns within this applicator.
  void applyCostModel(CostModel model);

  /// Apply the default cost model that solely uses the pattern's static
  /// benefit.
  void applyDefaultCostModel() {
    applyCostModel([](const Pattern &pattern) { return pattern.getBenefit(); });
  }

  /// Walk all of the patterns within the applicator.
  void walkAllPatterns(llvm::function_ref<void(const Pattern &)> walk);

private:
  struct Candidate {
    const RewritePattern *pattern;
    PatternBenefit benefit;
  };

  /// The list that owns the patterns used within this applicator.
  const FrozenRewritePatternSet &frozenPatternList;
  /// The set of patterns to match for each operation, stable sorted by benefit.
  llvm::DenseMap<InstructionName, SmallVector<Candidate, 2>> patterns;
  /// The set of patterns that may match against any operation type, stable
  /// sorted by benefit.
  SmallVector<Candidate, 1> anyOpPatterns;
};
} // namespace bir

#endif // BIR_REWRITE_PATTERNAPPLICATOR_H
