//===- ArchitectureRegistry.cpp - Architecture command-line parsing -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/ManagedStatic.h"

using namespace bir;
namespace cl = llvm::cl;

namespace {
struct ArchitectureInfo {
  std::string description;
  ArchitectureRegistryFunction builder;
  const llvm::DenseMap<StringRef, cl::Option *> &flags;
};
} // namespace

static llvm::ManagedStatic<llvm::StringMap<ArchitectureInfo>>
    architectureRegistry;

void bir::registerArchitecture(
    StringRef arg, StringRef description, ArchitectureRegistryFunction builder,
    const llvm::DenseMap<StringRef, cl::Option *> &flags) {
  architectureRegistry->try_emplace(
      arg, ArchitectureInfo{description.str(), std::move(builder), flags});
}

namespace {
/// Populate the value list from the registry as in MLIR's PassNameParser.
struct ArchitectureNameParser : cl::parser<const ArchitectureInfo *> {
  using parser::parser;
  void initialize() {
    parser::initialize();
    SmallVector<StringRef> names;
    for (auto &entry : *architectureRegistry)
      names.push_back(entry.getKey());
    llvm::sort(names);
    for (StringRef name : names) {
      auto &info = architectureRegistry->find(name)->second;
      addLiteralOption(name, &info, info.description);
    }
  }
};
} // namespace

namespace bir::detail {
struct ArchitectureCLParserImpl {
  ArchitectureCLParserImpl(StringRef arg, StringRef description)
      : selected(arg, cl::desc(description)) {}

  cl::opt<const ArchitectureInfo *, false, ArchitectureNameParser> selected;
};
} // namespace bir::detail

ArchitectureCLParser::ArchitectureCLParser(StringRef arg, StringRef description)
    : impl(std::make_unique<detail::ArchitectureCLParserImpl>(arg,
                                                              description)) {}

ArchitectureCLParser::~ArchitectureCLParser() = default;

LogicalResult ArchitectureCLParser::addToRegistry(DialectRegistry &registry,
                                                  Location loc,
                                                  StringRef defaultArch) const {
  const ArchitectureInfo *info = impl->selected.getValue();
  if (!info && !defaultArch.empty()) {
    auto it = architectureRegistry->find(defaultArch);
    if (it == architectureRegistry->end())
      return emitError(loc)
             << "unregistered architecture '" << defaultArch << "'";
    info = &it->second;
  }

  // Reject options for other architectures, independent of argument order.
  for (const auto &entry : *architectureRegistry) {
    if (&entry.second == info)
      continue;
    for (const auto &[name, flag] : entry.second.flags)
      if (flag->getNumOccurrences())
        return emitError(loc) << "--" << name << " requires --"
                              << impl->selected.ArgStr << "=" << entry.getKey();
  }
  return info ? info->builder(registry, loc) : success();
}
