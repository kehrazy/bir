//===- FrozenRewritePatternSet.cpp - Frozen patterns ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Rewrite/FrozenRewritePatternSet.h"

using namespace bir;

FrozenRewritePatternSet::FrozenRewritePatternSet()
    : impl(std::make_shared<Impl>()) {}

FrozenRewritePatternSet::FrozenRewritePatternSet(
    RewritePatternSet &&patterns, ArrayRef<std::string> disabledPatternLabels,
    ArrayRef<std::string> enabledPatternLabels)
    : impl(std::make_shared<Impl>()) {
  // Unqualified names match a pattern in any namespace.
  auto matchesAnyUserLabel = [](StringRef label,
                                ArrayRef<std::string> userLabels) {
    size_t pos = label.rfind("::");
    StringRef unqualified =
        (pos == StringRef::npos) ? label : label.substr(pos + 2);
    for (StringRef ul : userLabels) {
      if (label == ul)
        return true;
      if (!ul.contains("::") && unqualified == ul)
        return true;
    }
    return false;
  };

  for (std::unique_ptr<RewritePattern> &pat : patterns.getNativePatterns()) {
    // Don't add patterns that haven't been enabled by the user.
    if (!enabledPatternLabels.empty()) {
      auto isEnabledFn = [&](StringRef label) {
        return matchesAnyUserLabel(label, enabledPatternLabels);
      };
      if (!isEnabledFn(pat->getDebugName()) &&
          llvm::none_of(pat->getDebugLabels(), isEnabledFn))
        continue;
    }
    // Don't add patterns that have been disabled by the user.
    if (!disabledPatternLabels.empty()) {
      auto isDisabledFn = [&](StringRef label) {
        return matchesAnyUserLabel(label, disabledPatternLabels);
      };
      if (isDisabledFn(pat->getDebugName()) ||
          llvm::any_of(pat->getDebugLabels(), isDisabledFn))
        continue;
    }

    if (std::optional<InstructionName> rootName = pat->getRootKind()) {
      impl->nativeOpSpecificPatternMap[*rootName].push_back(pat.get());
      impl->nativeOpSpecificPatternList.push_back(std::move(pat));
      continue;
    }
    // A target may register an instruction or attach an interface after
    // freezing. Check these roots against the current model at match time.
    impl->nativeAnyOpPatterns.push_back(std::move(pat));
  }
}

FrozenRewritePatternSet::~FrozenRewritePatternSet() = default;
