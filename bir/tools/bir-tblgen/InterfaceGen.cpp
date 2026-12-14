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
#include "llvm/TableGen/CodeGenHelpers.h"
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
  StringRef uniqueName;
  StringRef result;
  std::optional<StringRef> description;
  std::string object = "odsObject";
  std::string impl = "odsImpl";
  std::string parameters;
  std::string arguments;
  StringRef separator;
};
} // namespace

Method::Method(const InterfaceMethod &method, const llvm::Record &def)
    : name(method.getName()), uniqueName(method.getUniqueName()),
      result(method.getReturnType()), description(method.getDescription()) {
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
  while (names.contains(impl))
    impl += '_';
}

static void emitConceptDecl(ArrayRef<Method> methods,
                            raw_indented_ostream &os) {
  auto scope = os.scope("struct Concept {\n", "};\n\n");
  for (const Method &method : methods)
    os << method.result << " (*" << method.uniqueName
       << ")(const Concept *, ::bir::Object" << method.separator
       << method.parameters << ");\n";
}

static void emitModelDecl(const Interface &interface, ArrayRef<Method> methods,
                          raw_indented_ostream &os) {
  for (StringRef model : {"Model", "FallbackModel"}) {
    bool isFallback = model == "FallbackModel";
    os << "template <typename "
       << (isFallback ? "ConcreteModel" : "ConcreteType") << ">\nstruct "
       << model << " : Concept";
    auto scope = os.scope(" {\n", "};\n\n");
    os << "using Interface = " << interface.getFullyQualifiedName() << ";\n"
       << "using ConcreteEntity = "
       << (isFallback ? "::bir::Object" : "ConcreteType") << ";\n"
       << "constexpr " << model << "() : Concept{";
    llvm::interleaveComma(
        methods, os, [&](const Method &method) { os << method.uniqueName; });
    os << "} {}\n\n";

    for (const Method &method : methods) {
      auto signature =
          tgfmt("static $0 $1(const Concept *$2, ::bir::Object $3$4$5)",
                nullptr, method.result, method.uniqueName,
                isFallback ? StringRef(method.impl) : StringRef(),
                method.object, method.separator, method.parameters);
      os << signature;
      auto body = os.scope(" {\n", "}\n");
      if (isFallback) {
        auto call = tgfmt(R"(
          using Entity = typename ConcreteModel::ConcreteEntity;
          return static_cast<const ConcreteModel *>($0)->$1(
              ::bir::detail::getModelValue<Entity>($2)$3$4);
        )",
                          nullptr, method.impl, method.name, method.object,
                          method.separator, method.arguments);
        os.printReindented(call.str());
      } else {
        os << tgfmt("return ::llvm::cast<ConcreteType>($0)->$1($2);\n", nullptr,
                    method.object, method.name, method.arguments);
      }
    }
  }
  os.printReindented(R"(
    template <typename ConcreteModel, typename ConcreteType>
    struct ExternalModel : FallbackModel<ConcreteModel> {
      using ConcreteEntity = ConcreteType;
    };
  )");
}

static void emitInterface(const Interface &interface,
                          raw_indented_ostream &os) {
  StringRef name = interface.getName();
  SmallVector<Method> methods;
  for (const InterfaceMethod &method : interface.getMethods())
    methods.emplace_back(method, interface.getDef());

  llvm::NamespaceEmitter ns(os, interface.getCppNamespace());
  os << "class " << name << ";\n";
  {
    llvm::NamespaceEmitter detail(os, "detail");
    os << "struct " << name << "Traits";
    auto scope = os.scope(" {\n", "};\n");
    emitConceptDecl(methods, os);
    emitModelDecl(interface, methods, os);
  }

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
          return this->getImpl()->$5(this->getImpl(), *this$3$4);
        }
      )",
                        nullptr, method.result, method.name, method.parameters,
                        method.separator, method.arguments, method.uniqueName);
      os.printReindented(body.str());
    }
  }
  os << "};\n";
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
