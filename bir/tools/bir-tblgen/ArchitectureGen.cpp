//===- ArchitectureGen.cpp - Architecture option generator ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "mlir/TableGen/GenInfo.h"
#include "mlir/TableGen/Pass.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/FormatVariadic.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using llvm::Record;
using llvm::RecordKeeper;
using mlir::tblgen::PassOption;

/// Emit the same option declarations as mlir-tblgen's PassGen, adding
/// each qualified name to the tool's top-level command line as well as
/// the architecture's option group.
static void emitOption(StringRef arch, PassOption opt, raw_ostream &os) {
  os.indent(2) << (opt.isListOption() ? "ListOption" : "Option");
  os << llvm::formatv(
      R"(<{0}> {1}{{*this, "{2}-{3}", ::llvm::cl::desc(R"PO({4})PO"))",
      opt.getType(), opt.getCppVariableName(), arch, opt.getArgument(),
      opt.getDescription().trim());
  os << ", ::llvm::cl::cat(category)";
  os << ", ::llvm::cl::sub(::llvm::cl::SubCommand::getTopLevel())";
  if (auto defaultVal = opt.getDefaultValue())
    os << ", ::llvm::cl::init(" << defaultVal->trim() << ")";
  if (auto flags = opt.getAdditionalFlags())
    os << ", " << *flags;
  os << "};\n";
}

/// Keep the architecture's cache key in lockstep with the constructor
/// arguments. This section can be included without linking PassOptions.
static void emitFeatures(const Record &def, ArrayRef<const Record *> features,
                         raw_ostream &os) {
  if (def.getValueAsString("cppNamespace").empty())
    llvm::PrintFatalError(def.getLoc(),
                          "architecture features require a C++ namespace");
  std::string guard = "GEN_ARCH_" + def.getName().upper() + "_FEATURES";
  os << "#ifdef " << guard << "\n#undef " << guard << "\n"
     << "struct Features {\n";
  for (const Record *feature : features) {
    PassOption opt(feature);
    if (opt.isListOption() || !opt.getDefaultValue() ||
        (opt.getType() != "bool" && opt.getType() != "unsigned"))
      llvm::PrintFatalError(
          feature->getLoc(),
          "expected a bool or unsigned feature with a default");
    os << "  /// " << opt.getDescription().trim() << "\n"
       << "  " << opt.getType() << " " << opt.getCppVariableName() << " = "
       << opt.getDefaultValue()->trim() << ";\n";
  }
  os << "\n  void profile(::llvm::FoldingSetNodeID &id) const {\n";
  for (const Record *feature : features) {
    PassOption opt(feature);
    os << "    id." << (opt.getType() == "bool" ? "AddBoolean" : "AddInteger")
       << "(" << opt.getCppVariableName() << ");\n";
  }
  os << "  }\n};\n#endif\n\n";
}

static void emitArchitecture(const Record &def, raw_ostream &os,
                             llvm::StringSet<> &flags) {
  StringRef name = def.getName();
  StringRef arg = def.getValueAsString("argument");
  auto interfaces = def.getValueAsListOfDefs("interfaces");
  os << "#ifdef GEN_ARCH_" << name.upper() << "_INTERFACES\n"
     << "#undef GEN_ARCH_" << name.upper() << "_INTERFACES\n"
     << "using Interfaces = InterfaceList<";
  llvm::interleaveComma(interfaces, os, [&](const Record *iface) {
    os << iface->getValueAsString("cppNamespace")
       << "::" << iface->getValueAsString("cppInterfaceName");
  });
  os << ">;\n#endif\n\n";
  auto options = def.getValueAsListOfDefs("options");
  auto features = def.getValueAsListOfDefs("features");
  if (!features.empty()) {
    emitFeatures(def, features, os);
    llvm::append_range(options, features);
  }
  os << "#ifdef GEN_ARCH_" << name.upper() << "\n"
     << "#undef GEN_ARCH_" << name.upper() << "\n"
     << "struct " << name << "Options : ::mlir::PassPipelineOptions<" << name
     << "Options> {\n";
  if (!options.empty())
    os << "  ::llvm::cl::OptionCategory category{\""
       << def.getValueAsString("summary") << " options\"};\n";
  llvm::StringSet<> variables;
  for (const Record *option : options) {
    PassOption opt(option);
    std::string flag = (arg + "-" + opt.getArgument()).str();
    if (!flags.insert(flag).second)
      llvm::PrintFatalError(def.getLoc(),
                            "duplicate architecture option '--" + flag + "'");
    if (!variables.insert(opt.getCppVariableName()).second)
      llvm::PrintFatalError(def.getLoc(), "duplicate option variable '" +
                                              opt.getCppVariableName() + "'");
    emitOption(arg, opt, os);
  }
  for (StringRef alias : def.getValueAsListOfStrings("aliases")) {
    if (!variables.contains(alias))
      llvm::PrintFatalError(def.getLoc(),
                            "unknown option variable '" + alias + "'");
    os << "  ::llvm::cl::alias " << alias << "Alias{\"" << alias
       << "\", ::llvm::cl::aliasopt(" << alias << "), ::llvm::cl::Hidden};\n";
  }
  os << "  const auto &getOptions() const { return OptionsMap; }\n";
  if (!features.empty()) {
    os << "  " << def.getValueAsString("cppNamespace")
       << "::Features getFeatures() const {\n    return {";
    llvm::interleaveComma(features, os, [&](const Record *feature) {
      os << PassOption(feature).getCppVariableName() << ".getValue()";
    });
    os << "};\n  }\n";
  }
  if (!options.empty())
    os << "  ::bir::LogicalResult addToRegistry(::bir::DialectRegistry &, "
          "::bir::Location) const;\n";
  else
    os << "  ::bir::LogicalResult addToRegistry(::bir::DialectRegistry "
          "&registry, "
          "::bir::Location) const {\n"
       << "    registry.addArchitecture<" << name << ">();\n"
       << "    return ::bir::success();\n  }\n";
  os << "};\n\n"
     << "inline void register" << name << "Architecture() {\n"
     << "  static ::bir::ArchitectureRegistration<" << name
     << "Options> registration(\"" << arg << "\", R\"ARCH("
     << def.getValueAsString("summary") << ")ARCH\");\n"
     << "}\n#endif\n\n";
}

static bool emitArchitectureDecls(const RecordKeeper &records,
                                  raw_ostream &os) {
  llvm::emitSourceFileHeader("Architecture registrations", os, records);
  llvm::StringSet<> arguments, flags;
  for (const Record *def : records.getAllDerivedDefinitions("Architecture")) {
    StringRef arg = def->getValueAsString("argument");
    if (arg.empty() || !arguments.insert(arg).second)
      llvm::PrintFatalError(
          def->getLoc(), "expected a unique non-empty architecture argument");
    emitArchitecture(*def, os, flags);
  }
  return false;
}

static GenRegistration
    genArchitectureDecls("gen-architecture-decls",
                         "Generate architecture options and registration",
                         emitArchitectureDecls);
