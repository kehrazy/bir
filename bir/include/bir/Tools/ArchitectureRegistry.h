//===- ArchitectureRegistry.h - Architecture registration -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_TOOLS_ARCHITECTUREREGISTRY_H
#define BIR_TOOLS_ARCHITECTUREREGISTRY_H

#include "bir/IR/Diagnostics.h"
#include "mlir/Pass/PassOptions.h"
#include "llvm/ADT/FunctionExtras.h"
#include "llvm/ADT/StringMap.h"

namespace bir {
class DialectRegistry;

/// Architectures and command-line options available to one driver.
/// Register each option group before parsing the command line.
class ArchitectureRegistry {
public:
  explicit ArchitectureRegistry(StringRef description)
      : selected("arch", llvm::cl::desc(description)) {}

  template <typename Options>
  void add(StringRef name, StringRef description) {
    auto [it, inserted] = entries.try_emplace(name);
    if (!inserted)
      return;
    auto options = std::make_unique<Options>();
    auto &entry = it->second;
    entry.flags = &options->getOptions();
    entry.configure = [options = std::move(options)](DialectRegistry &registry,
                                                     Location loc) {
      return options->addToRegistry(registry, loc);
    };
    selected.getParser().addLiteralOption(it->getKey(), &entry, description);
  }

  /// Install the selected factory for all contexts created by this driver.
  LogicalResult addToRegistry(DialectRegistry &registry, Location loc,
                              StringRef defaultArch = {}) const;

private:
  struct Entry {
    const llvm::DenseMap<StringRef, llvm::cl::Option *> *flags;
    llvm::unique_function<LogicalResult(DialectRegistry &, Location) const>
        configure;
  };
  llvm::StringMap<Entry> entries;
  llvm::cl::opt<const Entry *> selected;
};
} // namespace bir

#endif // BIR_TOOLS_ARCHITECTUREREGISTRY_H
