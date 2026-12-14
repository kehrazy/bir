//===- PatternApplicator.cpp - Apply rewrite patterns ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Rewrite/PatternApplicator.h"

using namespace bir;

PatternApplicator::PatternApplicator(
    const FrozenRewritePatternSet &frozenPatternList)
    : frozenPatternList(frozenPatternList) {}

PatternApplicator::~PatternApplicator() = default;

void PatternApplicator::applyCostModel(CostModel model) {
  patterns.clear();
  anyOpPatterns.clear();
  walkAllPatterns([&](const Pattern &pattern) {
    if (pattern.getBenefit().isImpossibleToMatch())
      return;
    PatternBenefit benefit = model(pattern);
    if (benefit.isImpossibleToMatch())
      return;
    Candidate candidate{static_cast<const RewritePattern *>(&pattern), benefit};
    if (auto name = pattern.getRootKind())
      patterns[*name].push_back(candidate);
    else
      anyOpPatterns.push_back(candidate);
  });

  auto compare = [](const Candidate &lhs, const Candidate &rhs) {
    return lhs.benefit > rhs.benefit;
  };
  for (auto &it : patterns)
    llvm::stable_sort(it.second, compare);
  llvm::stable_sort(anyOpPatterns, compare);
}

void PatternApplicator::walkAllPatterns(
    llvm::function_ref<void(const Pattern &)> walk) {
  for (const auto &it : frozenPatternList.getOpSpecificNativePatterns())
    for (const auto &pattern : it.second)
      walk(*pattern);
  for (const Pattern &it : frozenPatternList.getMatchAnyOpNativePatterns())
    walk(it);
}

LogicalResult PatternApplicator::matchAndRewrite(
    Instruction *op, PatternRewriter &rewriter,
    llvm::function_ref<bool(const Pattern &)> canApply,
    llvm::function_ref<void(const Pattern &)> onFailure,
    llvm::function_ref<LogicalResult(const Pattern &)> onSuccess) {
  ArrayRef<Candidate> opPatterns;
  auto it = patterns.find(op->getName());
  if (it != patterns.end())
    opPatterns = it->second;

  // Merge both lists by dynamic benefit, preferring specific roots on ties.
  ArrayRef<Candidate> anyPatterns = anyOpPatterns;
  while (!opPatterns.empty() || !anyPatterns.empty()) {
    bool useSpecific = anyPatterns.empty() ||
                       (!opPatterns.empty() && opPatterns.front().benefit >=
                                                   anyPatterns.front().benefit);
    auto &list = useSpecific ? opPatterns : anyPatterns;
    const RewritePattern &pattern = *list.front().pattern;
    list = list.drop_front();

    if (auto id = pattern.getRootInterfaceID())
      if (!op->getName().hasInterface(*id))
        continue;
    if (auto id = pattern.getRootTraitID())
      if (!op->getName().hasTrait(*id))
        continue;
    if (canApply && !canApply(pattern))
      continue;

    auto *listener =
        dyn_cast_if_present<RewriterBase::Listener>(rewriter.getListener());
    if (listener)
      listener->notifyPatternBegin(pattern, op);
    LogicalResult result = pattern.matchAndRewrite(op, rewriter);
    if (succeeded(result) && onSuccess)
      result = onSuccess(pattern);
    if (listener)
      listener->notifyPatternEnd(pattern, result);
    if (succeeded(result))
      return success();
    if (onFailure)
      onFailure(pattern);
  }
  return failure();
}
