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
#include "llvm/Support/raw_ostream.h"
#include <functional>

namespace bir {
class DialectRegistry;

using ArchitectureRegistryFunction =
    std::function<LogicalResult(DialectRegistry &, Location, StringRef)>;

/// Register a command-line spelling and a builder. The builder is invoked
/// after parsing, before any input chunks are processed.
void registerArchitecture(
    StringRef arg, StringRef description, ArchitectureRegistryFunction builder,
    void (*optHandler)(
        llvm::function_ref<void(const mlir::detail::PassOptions &)>));

/// Register an architecture using the same options as a pass pipeline.
/// Only the parsed configuration is captured by the dialect registry.
template <typename Options = mlir::EmptyPipelineOptions>
struct ArchitectureRegistration {
  ArchitectureRegistration(
      StringRef arg, StringRef description,
      std::function<LogicalResult(DialectRegistry &, Location, const Options &)>
          builder) {
    registerArchitecture(
        arg, description,
        [builder = std::move(builder)](DialectRegistry &registry, Location loc,
                                       StringRef optionsStr) {
          Options options;
          std::string message;
          llvm::raw_string_ostream os(message);
          if (failed(options.parseFromString(optionsStr, os))) {
            auto diag = emitError(loc, "invalid architecture options");
            diag << " '" << optionsStr << "'";
            if (!message.empty())
              diag.attachNote() << StringRef(message).trim();
            return failure();
          }
          return builder(registry, loc, options);
        },
        [](llvm::function_ref<void(const mlir::detail::PassOptions &)>
               handler) { handler(Options()); });
  }
};

namespace detail {
struct ArchitectureCLParserImpl;
} // namespace detail

/// Register a flag for each architecture, as PassPipelineCLParser does for
/// passes. Construct this after registering the architectures for the tool.
class ArchitectureCLParser {
public:
  ArchitectureCLParser(StringRef arg, StringRef description);
  ~ArchitectureCLParser();

  bool hasAnyOccurrences() const;
  bool contains(StringRef name) const;
  LogicalResult addToRegistry(DialectRegistry &registry, Location loc) const;

private:
  std::unique_ptr<detail::ArchitectureCLParserImpl> impl;
};
} // namespace bir

#endif // BIR_TOOLS_ARCHITECTUREREGISTRY_H
