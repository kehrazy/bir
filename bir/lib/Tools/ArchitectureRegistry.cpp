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
  void (*optHandler)(
      llvm::function_ref<void(const mlir::detail::PassOptions &)>);
};
} // namespace

static llvm::ManagedStatic<llvm::StringMap<ArchitectureInfo>>
    architectureRegistry;

void bir::registerArchitecture(
    StringRef arg, StringRef description, ArchitectureRegistryFunction builder,
    void (*optHandler)(
        llvm::function_ref<void(const mlir::detail::PassOptions &)>)) {
  architectureRegistry->try_emplace(
      arg, ArchitectureInfo{description.str(), std::move(builder), optHandler});
}

namespace {
/// The argument selects a registry entry. Retain the option text until the
/// driver has a diagnostic context and can invoke the architecture builder.
struct ArchitectureNameParser : cl::parser<const ArchitectureInfo *> {
  using parser::parser;
  void initialize() {
    parser::initialize();
    for (auto &entry : *architectureRegistry)
      addLiteralOption(entry.getKey(), &entry.second, entry.second.description);
  }

  bool parse(cl::Option &opt, StringRef name, StringRef arg,
             const ArchitectureInfo *&value) {
    if (parser::parse(opt, name, arg, value))
      return true;
    options = arg;
    return false;
  }

  size_t getOptionWidth(const cl::Option &opt) const override {
    size_t width = parser::getOptionWidth(opt) + 2;
    for (auto &entry : *architectureRegistry)
      entry.second.optHandler([&](const mlir::detail::PassOptions &opts) {
        width = std::max(width, opts.getOptionWidth() + 6);
      });
    return width;
  }

  void printOptionInfo(const cl::Option &opt, size_t width) const override {
    llvm::outs() << "  " << opt.HelpStr << '\n';
    SmallVector<StringRef> names;
    for (auto &entry : *architectureRegistry)
      names.push_back(entry.getKey());
    llvm::sort(names);
    for (StringRef name : names) {
      auto &info = architectureRegistry->find(name)->second;
      llvm::outs() << "    --" << name;
      opt.printHelpStr(info.description, width, name.size() + 6);
      info.optHandler([&](const mlir::detail::PassOptions &opts) {
        opts.printHelp(6, width);
      });
    }
  }

  StringRef options;
};
} // namespace

namespace bir::detail {
struct ArchitectureCLParserImpl {
  ArchitectureCLParserImpl(StringRef arg, StringRef description)
      : selected(arg, cl::desc(description), cl::ValueOptional) {}

  cl::opt<const ArchitectureInfo *, false, ArchitectureNameParser> selected;
  cl::opt<std::string> march{
      "march", cl::desc("Architecture with optional configuration"),
      cl::value_desc("name{options}")};
  cl::alias arch{"arch", cl::aliasopt(march), cl::desc("Alias for --march")};
};
} // namespace bir::detail

ArchitectureCLParser::ArchitectureCLParser(StringRef arg, StringRef description)
    : impl(std::make_unique<detail::ArchitectureCLParserImpl>(arg,
                                                              description)) {}

ArchitectureCLParser::~ArchitectureCLParser() = default;

bool ArchitectureCLParser::hasAnyOccurrences() const {
  return impl->selected.getNumOccurrences() || impl->march.getNumOccurrences();
}

bool ArchitectureCLParser::contains(StringRef name) const {
  if (impl->march.getNumOccurrences())
    return StringRef(impl->march).split('{').first == name;
  auto it = architectureRegistry->find(name);
  return it != architectureRegistry->end() &&
         impl->selected.getValue() == &it->second;
}

LogicalResult ArchitectureCLParser::addToRegistry(DialectRegistry &registry,
                                                  Location loc) const {
  if (!impl->march.getNumOccurrences()) {
    if (auto *info = impl->selected.getValue())
      return info->builder(registry, loc, impl->selected.getParser().options);
    return success();
  }
  if (impl->selected.getNumOccurrences())
    return emitError(loc,
                     "--march cannot be combined with an architecture flag");

  StringRef spec = impl->march;
  auto [name, options] = spec.split('{');
  if (name != spec && !options.consume_back("}"))
    return emitError(loc, "expected '}' after architecture options");
  auto it = architectureRegistry->find(name);
  if (it == architectureRegistry->end())
    return emitError(loc) << "unknown architecture '" << name << "'";
  return it->second.builder(registry, loc, options);
}
