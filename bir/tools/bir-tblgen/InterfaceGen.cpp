//===- InterfaceGen.cpp - Object interface generator ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "mlir/Support/IndentedOstream.h"
#include "mlir/TableGen/Format.h"
#include "mlir/TableGen/GenInfo.h"
#include "mlir/TableGen/Interfaces.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using namespace mlir::tblgen;
using llvm::RecordKeeper;

namespace {
/// The concept and models take the object as their first parameter. The public
/// view passes itself and exposes just the declared parameters.
struct Method {
  Method(const InterfaceMethod &method, const llvm::Record &def);

  StringRef name;
  StringRef result;
  std::optional<StringRef> description;
  std::string object = "odsObject";
  std::string parameters;
  std::string arguments;
  StringRef separator;
};
} // namespace

Method::Method(const InterfaceMethod &method, const llvm::Record &def)
    : name(method.getName()), result(method.getReturnType()),
      description(method.getDescription()) {
  if (method.isStatic() || method.isPureVirtual() || method.isDeclaration() ||
      method.getBody() || method.getDefaultImplementation())
    llvm::PrintFatalError(def.getLoc(),
                          "expected an instance method signature");

  llvm::StringSet<> names;
  llvm::raw_string_ostream params(parameters), args(arguments);
  for (const auto &arg : method.getArguments()) {
    if (arg.name.empty() || !names.insert(arg.name).second)
      llvm::PrintFatalError(def.getLoc(),
                            "expected distinct named arguments for " + name);
    params << separator << arg.type << " " << arg.name;
    args << separator << "::std::forward<" << arg.type << ">(" << arg.name
         << ")";
    separator = ", ";
  }
  while (names.contains(object))
    object += '_';
}

static void emitTraits(StringRef name, ArrayRef<Method> methods,
                       raw_indented_ostream &os) {
  os << "struct " << name << "Traits";
  auto traits = os.scope(" {\n", "};\n");
  os << "struct Concept : ::bir::detail::InterfaceConcept";
  {
    auto conceptScope = os.scope(" {\n", "};\n\n");
    for (const Method &method : methods)
      os << "virtual " << method.result << " " << method.name
         << "Impl(::bir::Object" << method.separator << method.parameters
         << ") const = 0;\n";
  }

  os << "template <typename ConcreteType>\nstruct Model : Concept";
  {
    auto model = os.scope(" {\n", "};\n\n");
    os << "using Interface = " << name << ";\n"
       << "using ObjectType = ConcreteType;\n";
    for (const Method &method : methods) {
      auto body = tgfmt(R"(
        $0 $1Impl(::bir::Object $2$3$4) const final {
          return ::llvm::cast<ConcreteType>($2)->$1($5);
        }
      )",
                        nullptr, method.result, method.name, method.object,
                        method.separator, method.parameters, method.arguments);
      os.printReindented(body.str());
    }
  }

  os << "template <typename ConcreteModel, typename ConcreteType>\n"
        "struct ExternalModel : Concept";
  {
    auto model = os.scope(" {\n", "};\n\n");
    os << "using Interface = " << name << ";\n"
       << "using ObjectType = ConcreteType;\n";
    for (const Method &method : methods) {
      auto body = tgfmt(R"(
        $0 $1Impl(::bir::Object $2$3$4) const final {
          return static_cast<const ConcreteModel *>(this)->$1(
              ::bir::detail::getModelValue<ConcreteType>($2)$3$5);
        }
      )",
                        nullptr, method.result, method.name, method.object,
                        method.separator, method.parameters, method.arguments);
      os.printReindented(body.str());
    }
  }
  os << "template <typename ConcreteModel>\n"
        "using FallbackModel = ExternalModel<ConcreteModel, ::bir::Object>;\n";
}

static void emitInterface(const Interface &interface,
                          raw_indented_ostream &os) {
  StringRef name = interface.getName();
  StringRef ns = interface.getCppNamespace();
  ns.consume_front("::");
  if (ns.empty())
    llvm::PrintFatalError(interface.getDef().getLoc(),
                          "expected a C++ namespace for " + name);

  SmallVector<Method> methods;
  for (const InterfaceMethod &method : interface.getMethods())
    methods.emplace_back(method, interface.getDef());

  os << "namespace " << ns << " {\nclass " << name
     << ";\n\nnamespace detail {\n";
  emitTraits(name, methods, os);
  os << "} // namespace detail\n\n";

  if (auto description = interface.getDescription())
    os.printReindented(description->trim(), "/// ") << "\n";
  auto declaration = tgfmt(R"(
    class $0 : public ::bir::ObjectInterface<$0, detail::$0Traits> {
    public:
      using ObjectInterface::ObjectInterface;
  )",
                           nullptr, name);
  os.printReindented(declaration.str());
  {
    auto scope = os.scope();
    for (const Method &method : methods) {
      if (method.description)
        os.printReindented(method.description->trim(), "/// ") << "\n";
      auto body = tgfmt(R"(
        $0 $1($2) const {
          return this->getImpl()->$1Impl(*this$3$4);
        }
      )",
                        nullptr, method.result, method.name, method.parameters,
                        method.separator, method.arguments);
      os.printReindented(body.str());
    }
  }
  os << "};\n} // namespace " << ns << "\n\n";
}

static bool emitInterfaces(const RecordKeeper &records, raw_ostream &output) {
  llvm::emitSourceFileHeader("BIR Object Interfaces", output);
  raw_indented_ostream os(output);
  for (const llvm::Record *def :
       records.getAllDerivedDefinitions("ObjectInterface")) {
    if (llvm::SrcMgr.FindBufferContainingLoc(def->getLoc().front()) ==
        llvm::SrcMgr.getMainFileID())
      emitInterface(Interface(def), os);
  }
  return false;
}

static GenRegistration genInterfaces("gen-object-interface-decls",
                                     "Generate BIR object interfaces",
                                     emitInterfaces);
