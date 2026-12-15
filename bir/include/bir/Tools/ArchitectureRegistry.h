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
#include <functional>

namespace bir {
class DialectRegistry;

using ArchitectureRegistryFunction =
    std::function<LogicalResult(DialectRegistry &, Location)>;

/// The option group and its flags outlive command-line parsing. Each
/// invocation of the builder captures a configuration for a new registry.
void registerArchitecture(
    StringRef arg, StringRef description, ArchitectureRegistryFunction builder,
    const llvm::DenseMap<StringRef, llvm::cl::Option *> &flags);

template <typename Options>
struct ArchitectureRegistration {
  ArchitectureRegistration(StringRef arg, StringRef description) {
    registerArchitecture(
        arg, description,
        [this](DialectRegistry &registry, Location loc) {
          return options.addToRegistry(registry, loc);
        },
        options.getOptions());
  }

private:
  Options options;
};

namespace detail {
struct ArchitectureCLParserImpl;
} // namespace detail

/// Populate the architecture selector from the registrations visible to
/// this tool. Construct the parser after registering the architectures.
class ArchitectureCLParser {
public:
  ArchitectureCLParser(StringRef arg, StringRef description);
  ~ArchitectureCLParser();

  LogicalResult addToRegistry(DialectRegistry &registry, Location loc,
                              StringRef defaultArch = {}) const;

private:
  std::unique_ptr<detail::ArchitectureCLParserImpl> impl;
};
} // namespace bir

#endif // BIR_TOOLS_ARCHITECTUREREGISTRY_H
