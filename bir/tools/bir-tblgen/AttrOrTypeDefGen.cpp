//===- AttrOrTypeDefGen.cpp - Attribute and type generator ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "AttrOrTypeFormatGen.h"
#include "CppGenUtilities.h"
#include "mlir/TableGen/AttrOrTypeDef.h"
#include "mlir/TableGen/Class.h"
#include "mlir/TableGen/CodeGenHelpers.h"
#include "mlir/TableGen/Format.h"
#include "mlir/TableGen/GenInfo.h"
#include "mlir/TableGen/Interfaces.h"
#include "llvm/ADT/SmallVectorExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/TableGen/CodeGenHelpers.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using namespace mlir::tblgen;
using llvm::PrintError;
using llvm::PrintFatalError;
using llvm::PrintFatalNote;
using llvm::Record;
using llvm::RecordKeeper;

/// Select a dialect explicitly when the input contains more than one.
static void collectAllDefs(StringRef selectedDialect,
                           ArrayRef<const Record *> records,
                           SmallVectorImpl<AttrOrTypeDef> &resultDefs) {
  // Nothing to do if no defs were found.
  if (records.empty())
    return;

  auto defs = llvm::map_range(
      records, [&](const Record *rec) { return AttrOrTypeDef(rec); });
  if (selectedDialect.empty()) {
    // If a dialect was not specified, ensure that all found defs belong to the
    // same dialect.
    if (!llvm::all_equal(llvm::map_range(
            defs, [](const auto &def) { return def.getDialect(); }))) {
      llvm::PrintFatalError("defs belonging to more than one dialect. Must "
                            "select one via '--(attr|type)defs-dialect'");
    }
    resultDefs.assign(defs.begin(), defs.end());
  } else {
    // Otherwise, generate the defs that belong to the selected dialect.
    auto dialectDefs = llvm::make_filter_range(defs, [&](const auto &def) {
      return def.getDialect().getName() == selectedDialect;
    });
    resultDefs.assign(dialectDefs.begin(), dialectDefs.end());
  }
}

//===----------------------------------------------------------------------===//
// DefGen
//===----------------------------------------------------------------------===//

namespace {
class DefGen {
public:
  /// Create the attribute or type class.
  DefGen(const AttrOrTypeDef &def);

  void emitDecl(raw_ostream &os) const {
    if (storageCls && def.genStorageClass()) {
      llvm::NamespaceEmitter ns(os, def.getStorageNamespace());
      os << "struct " << def.getStorageClassName() << ";\n";
    }
    defCls.writeDeclTo(os);
  }
  void emitDef(raw_ostream &os) const {
    if (storageCls && def.genStorageClass()) {
      llvm::NamespaceEmitter ns(os, def.getStorageNamespace());
      storageCls->writeDeclTo(os); // everything is inline
    }
    defCls.writeDefTo(os);
  }

  /// Returns the headers that need to be included for the class to parse.
  ArrayRef<StringRef> getRequiredIncludes() const { return requiredIncludes; }

private:
  /// Add traits from the TableGen definition to the class.
  void createParentWithTraits();
  void emitTopLevelDeclarations();
  void emitName();
  void emitDialectName();
  void emitParserPrinter();
  /// Emit parameter accessors, if required.
  void emitAccessors();
  /// Emit interface methods.
  void emitInterfaceMethods();

  //===--------------------------------------------------------------------===//
  // Builder Emission

  /// Emit the default builder `Attribute::get`
  void emitBuilders();
  void emitDefaultBuilder();
  void emitCheckedBuilder();
  void emitCheckedCustomBuilder(const AttrOrTypeBuilder &builder);
  void emitVerifierDecl();
  void emitInvariantsVerifierImpl();
  void emitInvariantsVerifier(bool hasImpl, bool hasCustomVerifier);
  /// Emit a custom builder.
  void emitCustomBuilder(const AttrOrTypeBuilder &builder);

  //===--------------------------------------------------------------------===//
  // Interface Method Emission

  /// Emit methods for a trait.
  void emitTraitMethods(const InterfaceTrait &trait);
  /// Emit a trait method.
  void emitTraitMethod(const InterfaceMethod &method);
  /// Generate a using declaration for a trait method.
  void genTraitMethodUsingDecl(const InterfaceTrait &trait,
                               const InterfaceMethod &method);

  //===--------------------------------------------------------------------===//
  // Storage Class Emission
  void emitStorageClass();
  /// Generate the storage class constructor.
  void emitStorageConstructor();
  /// Emit the key type `KeyTy`.
  void emitKeyType();
  /// Emit the equality comparison operator.
  void emitEquals();
  /// Emit the key hash function.
  void emitHashKey();
  /// Emit the function to construct the storage class.
  void emitConstruct();

  //===--------------------------------------------------------------------===//
  // Utility Function Declarations

  /// Get the method parameters for a def builder, where the first several
  /// parameters may be different.
  SmallVector<MethodParameter>
  getBuilderParams(std::initializer_list<MethodParameter> prefix) const;

  //===--------------------------------------------------------------------===//
  // Class fields

  /// The attribute or type definition.
  const AttrOrTypeDef &def;
  /// The list of attribute or type parameters.
  ArrayRef<AttrOrTypeParameter> params;
  /// The attribute or type class.
  Class defCls;
  /// An optional attribute or type storage class. The storage class will
  /// exist if and only if the def has more than zero parameters.
  std::optional<Class> storageCls;

  /// The C++ base value of the def, either "Attribute" or "Type".
  StringRef valueType;
  /// The prefix/suffix of the TableGen def name, either "Attr" or "Type".
  StringRef defType;

  /// The set of using declarations for trait methods.
  llvm::StringSet<> interfaceUsingNames;

  /// The headers required by the class.
  SmallVector<StringRef> requiredIncludes;
};
} // namespace

DefGen::DefGen(const AttrOrTypeDef &def)
    : def(def), params(def.getParameters()), defCls(def.getCppClassName()),
      valueType(isa<AttrDef>(def) ? "Attribute" : "Type"),
      defType(isa<AttrDef>(def) ? "Attr" : "Type") {
  // Check that all parameters have names and record the headers declaring
  // their types.
  for (const AttrOrTypeParameter &param : def.getParameters()) {
    if (param.isAnonymous())
      llvm::PrintFatalError("all parameters must have a name");
    llvm::append_range(requiredIncludes, param.getCppIncludes());
  }

  // If a storage class is needed, create one.
  if (def.getNumParameters() > 0)
    storageCls.emplace(def.getStorageClassName(), /*isStruct=*/true);

  // Create the parent class with any indicated traits.
  createParentWithTraits();
  // Emit top-level declarations.
  emitTopLevelDeclarations();
  // Emit builders for defs with parameters
  if (storageCls)
    emitBuilders();
  // Emit the type name.
  emitName();
  // Emit the dialect name.
  emitDialectName();
  // Emit verification of type constraints.
  bool genVerifyInvariantsImpl = def.genVerifyInvariantsImpl();
  if (storageCls && genVerifyInvariantsImpl)
    emitInvariantsVerifierImpl();
  // Emit the custom verifier (written by the user).
  bool genVerifyDecl = def.genVerifyDecl();
  if (storageCls && genVerifyDecl)
    emitVerifierDecl();
  // Emit the "verifyInvariants" function if there is any verification at all.
  if (storageCls)
    emitInvariantsVerifier(genVerifyInvariantsImpl, genVerifyDecl);
  if (def.getMnemonic())
    emitParserPrinter();
  if (def.genAccessors())
    emitAccessors();
  emitInterfaceMethods();
  defCls.finalize();
  // Emit a storage class if one is needed
  if (storageCls && def.genStorageClass())
    emitStorageClass();
}

void DefGen::createParentWithTraits() {
  ParentClass defParent(strfmt("::bir::{0}::{1}Base", valueType, defType));
  defParent.addTemplateParam(def.getCppClassName());
  StringRef baseClass = def.getCppBaseClassName();
  if (baseClass.consume_front("::mlir::"))
    defParent.addTemplateParam(("::bir::" + baseClass).str());
  else
    defParent.addTemplateParam(baseClass);
  defParent.addTemplateParam(storageCls
                                 ? strfmt("{0}::{1}", def.getStorageNamespace(),
                                          def.getStorageClassName())
                                 : strfmt("::bir::{0}Storage", valueType));
  SmallVector<std::string> traitNames;
  for (auto &trait : def.getTraits()) {
    // Skip PredTrait as it doesn't generate a C++ trait class.
    if (isa<PredTrait>(&trait))
      continue;
    traitNames.push_back(
        isa<NativeTrait>(&trait)
            ? cast<NativeTrait>(&trait)->getFullyQualifiedTraitName()
            : cast<InterfaceTrait>(&trait)->getFullyQualifiedTraitName());
    llvm::append_range(requiredIncludes, trait.getCppIncludes());
  }
  for (auto &traitName : traitNames)
    defParent.addTemplateParam(traitName);
  defCls.addParent(std::move(defParent));
}

/// Include declarations specified on NativeTrait
static std::string formatExtraDeclarations(const AttrOrTypeDef &def) {
  SmallVector<StringRef> extraDeclarations;
  // Include extra class declarations from NativeTrait
  for (const auto &trait : def.getTraits()) {
    if (auto *attrOrTypeTrait = dyn_cast<tblgen::NativeTrait>(&trait)) {
      StringRef value = attrOrTypeTrait->getExtraConcreteClassDeclaration();
      if (value.empty())
        continue;
      extraDeclarations.push_back(value);
    }
  }
  if (std::optional<StringRef> extraDecl = def.getExtraDecls()) {
    extraDeclarations.push_back(*extraDecl);
  }
  return llvm::join(extraDeclarations, "\n");
}

/// Extra class definitions have a `$cppClass` substitution that is to be
/// replaced by the C++ class name.
static std::string formatExtraDefinitions(const AttrOrTypeDef &def) {
  SmallVector<StringRef> extraDefinitions;
  // Include extra class definitions from NativeTrait
  for (const auto &trait : def.getTraits()) {
    if (auto *attrOrTypeTrait = dyn_cast<tblgen::NativeTrait>(&trait)) {
      StringRef value = attrOrTypeTrait->getExtraConcreteClassDefinition();
      if (value.empty())
        continue;
      extraDefinitions.push_back(value);
    }
  }
  if (std::optional<StringRef> extraDef = def.getExtraDefs()) {
    extraDefinitions.push_back(*extraDef);
  }
  FmtContext ctx = FmtContext().addSubst("cppClass", def.getCppClassName());
  return tgfmtOrFatal(FmtOrigin::at(def.getLoc(), "attribute/type template"),
                      llvm::join(extraDefinitions, "\n"), ctx);
}

void DefGen::emitTopLevelDeclarations() {
  // Inherit constructors from the attribute or type class.
  defCls.declare<VisibilityDeclaration>(Visibility::Public);
  defCls.declare<UsingDeclaration>("Base::Base");

  // Emit the extra declarations first in case there's a definition in there.
  std::string extraDecl = formatExtraDeclarations(def);
  std::string extraDef = formatExtraDefinitions(def);
  defCls.declare<ExtraClassDeclaration>(std::move(extraDecl),
                                        std::move(extraDef));
}

void DefGen::emitName() {
  StringRef name;
  if (auto *attrDef = dyn_cast<AttrDef>(&def)) {
    name = attrDef->getAttrName();
  } else {
    auto *typeDef = cast<TypeDef>(&def);
    name = typeDef->getTypeName();
  }
  std::string nameDecl =
      strfmt("static constexpr ::llvm::StringLiteral name = \"{0}\";\n", name);
  defCls.declare<ExtraClassDeclaration>(std::move(nameDecl));
}

void DefGen::emitDialectName() {
  std::string decl =
      strfmt("static constexpr ::llvm::StringLiteral dialectName = \"{0}\";\n",
             def.getDialect().getName());
  defCls.declare<ExtraClassDeclaration>(std::move(decl));
}

void DefGen::emitBuilders() {
  if (!def.skipDefaultBuilders()) {
    emitDefaultBuilder();
    if (def.genVerifyDecl() || def.genVerifyInvariantsImpl())
      emitCheckedBuilder();
  }
  for (auto &builder : def.getBuilders()) {
    emitCustomBuilder(builder);
    if (def.genVerifyDecl() || def.genVerifyInvariantsImpl())
      emitCheckedCustomBuilder(builder);
  }
}

void DefGen::emitVerifierDecl() {
  defCls.declareStaticMethod(
      "::llvm::LogicalResult", "verify",
      getBuilderParams({{"::llvm::function_ref<::bir::InFlightDiagnostic()>",
                         "emitError"}}));
}

static const char *const patternParameterVerificationCode = R"(
if (!({0})) {
  emitError() << "failed to verify '{1}': {2}";
  return ::bir::failure();
}
)";

void DefGen::emitInvariantsVerifierImpl() {
  SmallVector<MethodParameter> builderParams = getBuilderParams(
      {{"::llvm::function_ref<::bir::InFlightDiagnostic()>", "emitError"}});
  Method *verifier =
      defCls.addMethod("::llvm::LogicalResult", "verifyInvariantsImpl",
                       Method::Static, builderParams);
  verifier->body().indent();

  // Generate verification for each parameter that is a type constraint.
  for (auto it : llvm::enumerate(def.getParameters())) {
    const AttrOrTypeParameter &param = it.value();
    std::optional<Constraint> constraint = param.getConstraint();
    // No verification needed for parameters that are not type constraints.
    if (!constraint.has_value())
      continue;
    FmtContext ctx;
    // Note: Skip over the first method parameter (`emitError`).
    ctx.withSelf(builderParams[it.index() + 1].getName());
    std::string condition =
        tgfmtOrFatal(FmtOrigin::at(constraint->getDef().getLoc(),
                                   "parameter constraint predicate")
                         .withUse(def.getLoc(), "attribute/type verifier"),
                     constraint->getConditionTemplate(), ctx);
    verifier->body() << formatv(patternParameterVerificationCode, condition,
                                param.getName(), constraint->getSummary())
                     << "\n";
  }
  {
    // Generate verification for PredTraits.
    FmtContext traitCtx;
    for (auto it : llvm::enumerate(def.getParameters())) {
      // Note: Skip over the first method parameter (`emitError`).
      traitCtx.addSubst(it.value().getName(),
                        builderParams[it.index() + 1].getName());
    }
    for (const Trait &trait : def.getTraits()) {
      if (auto *t = dyn_cast<PredTrait>(&trait)) {
        verifier->body() << tgfmtOrFatal(
            FmtOrigin::at(def.getLoc(), "attribute/type template"),
            "if (!($0)) {\n"
            "  emitError() << \"failed to verify that $1\";\n"
            "  return ::bir::failure();\n"
            "}\n",
            traitCtx,
            tgfmtOrFatal(FmtOrigin::at(t->getDef().getLoc(), "trait predicate")
                             .withUse(def.getLoc(), "attribute/type verifier"),
                         t->getPredTemplate(), traitCtx),
            t->getSummary());
      }
    }
  }

  verifier->body() << "return ::bir::success();";
}

void DefGen::emitInvariantsVerifier(bool hasImpl, bool hasCustomVerifier) {
  if (!hasImpl && !hasCustomVerifier)
    return;
  defCls.declare<UsingDeclaration>("Base::getChecked");
  SmallVector<MethodParameter> builderParams = getBuilderParams(
      {{"::llvm::function_ref<::bir::InFlightDiagnostic()>", "emitError"}});
  Method *verifier =
      defCls.addMethod("::llvm::LogicalResult", "verifyInvariants",
                       Method::Static, builderParams);
  verifier->body().indent();

  auto emitVerifierCall = [&](StringRef name) {
    verifier->body() << strfmt("if (::bir::failed({0}(", name);
    llvm::interleaveComma(
        llvm::map_range(builderParams,
                        [](auto &param) { return param.getName(); }),
        verifier->body());
    verifier->body() << ")))\n";
    verifier->body() << "  return ::bir::failure();\n";
  };

  if (hasImpl) {
    // Call the verifier that checks the type constraints.
    emitVerifierCall("verifyInvariantsImpl");
  }
  if (hasCustomVerifier) {
    // Call the custom verifier that is provided by the user.
    emitVerifierCall("verify");
  }
  verifier->body() << "return ::bir::success();";
}

void DefGen::emitParserPrinter() {
  auto *mnemonic = defCls.addStaticMethod<Method::Constexpr>(
      "::llvm::StringLiteral", "getMnemonic");
  mnemonic->body().indent() << strfmt("return {\"{0}\"};", *def.getMnemonic());

  if (def.hasCustomAssemblyFormat() && def.getAssemblyFormat())
    PrintFatalError(
        def.getLoc(),
        "cannot specify both 'assemblyFormat' and 'hasCustomAssemblyFormat'");
  if (def.getAssemblyFormat())
    requiredIncludes.push_back("bir/IR/DialectImplementation.h");
  // Declare the parser and printer, if needed.
  bool hasAssemblyFormat = def.getAssemblyFormat().has_value();
  if (!def.hasCustomAssemblyFormat() && !hasAssemblyFormat)
    return;

  // Declare the parser.
  SmallVector<MethodParameter> parserParams;
  parserParams.emplace_back("::bir::AsmParser &", "odsParser");
  if (isa<AttrDef>(&def))
    parserParams.emplace_back("::bir::Type", "odsType");
  Method *parser = nullptr;
  // Builtin types are parsed directly by the assembly parser.
  if (hasAssemblyFormat || !def.getDialect().getName().empty())
    parser = defCls.addMethod(strfmt("::bir::{0}", valueType), "parse",
                              hasAssemblyFormat ? Method::Static
                                                : Method::StaticDeclaration,
                              std::move(parserParams));
  defCls.declare<UsingDeclaration>("Base::print");
  // Declare the printer.
  auto props = hasAssemblyFormat ? Method::Const : Method::ConstDeclaration;
  Method *printer =
      defCls.addMethod("void", "print", props,
                       MethodParameter("::bir::AsmPrinter &", "odsPrinter"));
  // Emit the bodies if we are using the declarative format.
  if (hasAssemblyFormat)
    return bir::tblgen::generateAttrOrTypeFormat(def, parser->body(),
                                                 printer->body());
}

void DefGen::emitAccessors() {
  for (auto &param : params) {
    Method *m = defCls.addMethod(
        param.getCppAccessorType(), param.getAccessorName(),
        def.genStorageClass() ? Method::Const : Method::ConstDeclaration);
    // Generate accessor definitions only if we also generate the storage
    // class. Otherwise, let the user define the exact accessor definition.
    if (!def.genStorageClass())
      continue;
    m->body().indent() << "return getImpl()->" << param.getName() << ";";
  }
}

void DefGen::emitInterfaceMethods() {
  for (auto &traitDef : def.getTraits())
    if (auto *trait = dyn_cast<InterfaceTrait>(&traitDef))
      if (trait->shouldDeclareMethods())
        emitTraitMethods(*trait);
}

//===----------------------------------------------------------------------===//
// Builder Emission
//===----------------------------------------------------------------------===//

SmallVector<MethodParameter>
DefGen::getBuilderParams(std::initializer_list<MethodParameter> prefix) const {
  SmallVector<MethodParameter> builderParams;
  builderParams.append(prefix.begin(), prefix.end());
  for (auto &param : params)
    builderParams.emplace_back(param.getCppType(), param.getName());
  return builderParams;
}

void DefGen::emitDefaultBuilder() {
  Method *m = defCls.addStaticMethod(
      def.getCppClassName(), "get",
      getBuilderParams({{"::bir::BIRContext *", "context"}}));
  MethodBody &body = m->body().indent();
  auto scope = body.scope("return Base::get(context", ");");
  for (const auto &param : params)
    body << ", std::move(" << param.getName() << ")";
}

void DefGen::emitCheckedBuilder() {
  Method *m = defCls.addStaticMethod(
      def.getCppClassName(), "getChecked",
      getBuilderParams(
          {{"::llvm::function_ref<::bir::InFlightDiagnostic()>", "emitError"},
           {"::bir::BIRContext *", "context"}}));
  MethodBody &body = m->body().indent();
  auto scope = body.scope("return Base::getChecked(emitError, context", ");");
  for (const auto &param : params)
    body << ", std::move(" << param.getName() << ")";
}

static SmallVector<MethodParameter>
getCustomBuilderParams(std::initializer_list<MethodParameter> prefix,
                       const AttrOrTypeBuilder &builder) {
  auto params = builder.getParameters();
  SmallVector<MethodParameter> builderParams;
  builderParams.append(prefix.begin(), prefix.end());
  if (!builder.hasInferredContextParameter())
    builderParams.emplace_back("::bir::BIRContext *", "context");
  for (auto &param : params) {
    builderParams.emplace_back(param.getCppType(), *param.getName(),
                               param.getDefaultValue());
  }
  return builderParams;
}

static std::string getSignature(const Method &m) {
  std::string signature;
  llvm::raw_string_ostream os(signature);
  raw_indented_ostream indentedOs(os);
  m.writeDeclTo(indentedOs);
  return signature;
}

static void emitDuplicatedBuilderError(const Method &currentMethod,
                                       StringRef methodName,
                                       const Class &defCls,
                                       const AttrOrTypeDef &def) {

  // Try to search for method that makes `get` redundant.
  auto loc = def.getDef()->getFieldLoc("builders");
  for (auto &method : defCls.getMethods()) {
    if (method->getName() == methodName &&
        method->makesRedundant(currentMethod)) {
      PrintError(loc, llvm::Twine("builder `") + methodName +
                          "` conflicts with an existing builder. ");
      PrintFatalNote(llvm::Twine("A new builder with signature:\n") +
                     getSignature(currentMethod) +
                     "\nis shadowed by an existing builder with signature:\n" +
                     getSignature(*method) +
                     "\nPlease remove one of the conflicting "
                     "definitions.");
    }
  }

  PrintFatalError(loc, "Failed to generate builder " + methodName);
}

void DefGen::emitCustomBuilder(const AttrOrTypeBuilder &builder) {
  // Don't emit a body if there isn't one.
  auto props = builder.getBody() ? Method::Static : Method::StaticDeclaration;
  StringRef returnType = def.getCppClassName();
  if (std::optional<StringRef> builderReturnType = builder.getReturnType())
    returnType = *builderReturnType;

  llvm::StringRef methodName = "get";
  const auto parameters = getCustomBuilderParams({}, builder);
  Method *m = defCls.addMethod(returnType, methodName, props, parameters);

  // If method is pruned, report error and terminate.
  if (!m) {
    auto curMethod = Method(returnType, methodName, props, parameters);
    emitDuplicatedBuilderError(curMethod, methodName, defCls, def);
  }

  if (!builder.getBody())
    return;

  // Format the body and emit it.
  FmtContext ctx;
  ctx.addSubst("_get", "Base::get");
  if (!builder.hasInferredContextParameter())
    ctx.addSubst("_ctxt", "context");
  std::string bodyStr =
      tgfmtOrFatal(FmtOrigin::at(def.getLoc(), "attribute/type template"),
                   *builder.getBody(), ctx);
  m->body().indent().getStream().printReindented(bodyStr);
}

static std::string replaceInStr(std::string str, StringRef from, StringRef to) {
  size_t pos = 0;
  while ((pos = str.find(from.data(), pos, from.size())) != std::string::npos)
    str.replace(pos, from.size(), to.data(), to.size());
  return str;
}

void DefGen::emitCheckedCustomBuilder(const AttrOrTypeBuilder &builder) {
  // Don't emit a body if there isn't one.
  auto props = builder.getBody() ? Method::Static : Method::StaticDeclaration;
  StringRef returnType = def.getCppClassName();
  if (std::optional<StringRef> builderReturnType = builder.getReturnType())
    returnType = *builderReturnType;

  llvm::StringRef methodName = "getChecked";
  auto parameters = getCustomBuilderParams(
      {{"::llvm::function_ref<::bir::InFlightDiagnostic()>", "emitError"}},
      builder);
  Method *m = defCls.addMethod(returnType, methodName, props, parameters);

  // If method is pruned, report error and terminate.
  if (!m) {
    auto curMethod = Method(returnType, methodName, props, parameters);
    emitDuplicatedBuilderError(curMethod, methodName, defCls, def);
  }

  if (!builder.getBody())
    return;

  // Format the body and emit it. Replace $_get(...) with
  // Base::getChecked(emitError, ...)
  FmtContext ctx;
  if (!builder.hasInferredContextParameter())
    ctx.addSubst("_ctxt", "context");
  std::string bodyStr = replaceInStr(builder.getBody()->str(), "$_get(",
                                     "Base::getChecked(emitError, ");
  bodyStr = tgfmtOrFatal(FmtOrigin::at(def.getLoc(), "attribute/type template"),
                         bodyStr, ctx);
  m->body().indent().getStream().printReindented(bodyStr);
}

void DefGen::emitTraitMethods(const InterfaceTrait &trait) {
  // Get the set of methods that should always be declared.
  auto alwaysDeclaredMethods = trait.getAlwaysDeclaredMethods();
  llvm::StringSet<> alwaysDeclared;
  alwaysDeclared.insert_range(alwaysDeclaredMethods);

  Interface iface = trait.getInterface();
  for (auto &method : iface.getMethods()) {
    // Don't declare if the method has a body. Or if the method has a default
    // implementation and the def didn't request that it always be declared.
    if (method.getBody())
      continue;
    if (method.getDefaultImplementation() &&
        !alwaysDeclared.count(method.getName())) {
      genTraitMethodUsingDecl(trait, method);
      continue;
    }
    emitTraitMethod(method);
  }
}

void DefGen::emitTraitMethod(const InterfaceMethod &method) {
  // All interface methods are declaration-only.
  auto props =
      method.isStatic() ? Method::StaticDeclaration : Method::ConstDeclaration;
  SmallVector<MethodParameter> params;
  for (auto &param : method.getArguments())
    params.emplace_back(param.type, param.name);
  defCls.addMethod(method.getReturnType(), method.getName(), props,
                   std::move(params));
}

void DefGen::genTraitMethodUsingDecl(const InterfaceTrait &trait,
                                     const InterfaceMethod &method) {
  std::string name = (llvm::Twine(trait.getFullyQualifiedTraitName()) + "<" +
                      def.getCppClassName() + ">::" + method.getName())
                         .str();
  if (interfaceUsingNames.insert(name).second)
    defCls.declare<UsingDeclaration>(std::move(name));
}

//===----------------------------------------------------------------------===//
// Storage Class Emission
//===----------------------------------------------------------------------===//

void DefGen::emitStorageConstructor() {
  Constructor *ctor =
      storageCls->addConstructor<Method::Inline>(getBuilderParams({}));
  for (auto &param : params) {
    std::string movedValue = ("std::move(" + param.getName() + ")").str();
    ctor->addMemberInitializer(param.getName(), movedValue);
  }
}

void DefGen::emitKeyType() {
  std::string keyType("std::tuple<");
  llvm::raw_string_ostream os(keyType);
  llvm::interleaveComma(params, os,
                        [&](auto &param) { os << param.getCppType(); });
  os << '>';
  storageCls->declare<UsingDeclaration>("KeyTy", std::move(os.str()));

  // Add a method to construct the key type from the storage.
  Method *m = storageCls->addConstMethod<Method::Inline>("KeyTy", "getAsKey");
  m->body().indent() << "return KeyTy(";
  llvm::interleaveComma(params, m->body().indent(),
                        [&](auto &param) { m->body() << param.getName(); });
  m->body() << ");";
}

void DefGen::emitEquals() {
  Method *eq = storageCls->addConstMethod<Method::Inline>(
      "bool", "operator==", MethodParameter("const KeyTy &", "tblgenKey"));
  auto &body = eq->body().indent();
  auto scope = body.scope("return (", ");");
  const auto eachFn = [&](auto it) {
    FmtContext ctx({{"_lhs", it.value().getName()},
                    {"_rhs", strfmt("std::get<{0}>(tblgenKey)", it.index())}});
    body << tgfmtOrFatal(FmtOrigin::at(def.getLoc(), "attribute/type template"),
                         it.value().getComparator(), ctx);
  };
  llvm::interleave(llvm::enumerate(params), body, eachFn, ") && (");
}

void DefGen::emitHashKey() {
  Method *hash = storageCls->addStaticInlineMethod(
      "::llvm::hash_code", "hashKey",
      MethodParameter("const KeyTy &", "tblgenKey"));
  auto &body = hash->body().indent();
  auto scope = body.scope("return ::llvm::hash_combine(", ");");
  llvm::interleaveComma(llvm::enumerate(params), body, [&](auto it) {
    body << llvm::formatv("std::get<{0}>(tblgenKey)", it.index());
  });
}

void DefGen::emitConstruct() {
  Method *construct = storageCls->addMethod(
      strfmt("{0} *", def.getStorageClassName()), "construct",
      def.hasStorageCustomConstructor() ? Method::StaticDeclaration
                                        : Method::StaticInline,
      MethodParameter(strfmt("::bir::{0}StorageAllocator &", valueType),
                      "allocator"),
      MethodParameter("KeyTy &&", "tblgenKey"));
  if (!def.hasStorageCustomConstructor()) {
    auto &body = construct->body().indent();
    for (const auto &it : llvm::enumerate(params)) {
      body << formatv("auto {0} = std::move(std::get<{1}>(tblgenKey));\n",
                      it.value().getName(), it.index());
    }
    // Use the parameters' custom allocator code, if provided.
    FmtContext ctx = FmtContext().addSubst("_allocator", "allocator");
    for (auto &param : params) {
      if (std::optional<StringRef> allocCode = param.getAllocator()) {
        ctx.withSelf(param.getName()).addSubst("_dst", param.getName());
        body << tgfmtOrFatal(
                    FmtOrigin::at(def.getLoc(), "attribute/type template"),
                    *allocCode, ctx)
             << '\n';
      }
    }
    auto scope =
        body.scope(strfmt("return new (allocator.allocate<{0}>()) {0}(",
                          def.getStorageClassName()),
                   ");");
    llvm::interleaveComma(params, body, [&](auto &param) {
      body << "std::move(" << param.getName() << ")";
    });
  }
}

void DefGen::emitStorageClass() {
  // Add the appropriate parent class.
  storageCls->addParent(strfmt("::bir::{0}Storage", valueType));
  // Add the constructor.
  emitStorageConstructor();
  // Declare the key type.
  emitKeyType();
  // Add the comparison method.
  emitEquals();
  // Emit the key hash method.
  emitHashKey();
  // Emit the storage constructor. Just declare it if the user wants to define
  // it themself.
  emitConstruct();
  // Emit the storage class members as public, at the very end of the struct.
  storageCls->finalize();
  for (auto &param : params) {
    if (param.getCppType().contains("APInt") && !param.hasCustomComparator()) {
      PrintFatalError(
          def.getLoc(),
          "Using a raw APInt parameter without a custom comparator is "
          "not supported because an assert in the equality operator is "
          "triggered when the two APInts have different bit widths. This can "
          "lead to unexpected crashes. Use an `APIntParameter` or "
          "provide a custom comparator.");
    }
    storageCls->declare<Field>(param.getCppType(), param.getName());
  }
}

namespace {
class DefGenerator {
public:
  DefGenerator(const RecordKeeper &records, raw_ostream &os, StringRef defType,
               StringRef selectedDialect)
      : records(records), os(os), defType(defType) {
    collectAllDefs(selectedDialect,
                   records.getAllDerivedDefinitions((defType + "Def").str()),
                   defs);
  }

  bool emitDecls();
  bool emitDefs();

private:
  void emitTypeDefList(ArrayRef<AttrOrTypeDef> defs);

  const RecordKeeper &records;
  raw_ostream &os;
  StringRef defType;
  SmallVector<AttrOrTypeDef> defs;
};
} // namespace

bool DefGenerator::emitDecls() {
  llvm::emitSourceFileHeader((defType + "Def Declarations").str(), os, records);
  llvm::IfDefEmitter scope(os, "GET_" + defType.upper() + "DEF_CLASSES");
  if (defs.empty())
    return false;

  SmallVector<StringRef> includes{
      defType == "Type" ? "bir/IR/Types.h" : "bir/IR/OpImplementation.h"};
  std::string declarations;
  llvm::raw_string_ostream declOs(declarations);
  StringRef cppNamespace = defs.front().getDialect().getCppNamespace();
  {
    llvm::NamespaceEmitter ns(declOs, cppNamespace);
    // Declare all the def classes first (in case they reference each other).
    for (const AttrOrTypeDef &def : defs) {
      bir::tblgen::emitSummaryAndDescComments(declOs, def.getSummary(),
                                              def.getDescription());
      declOs << "class " << def.getCppClassName() << ";\n";
    }
    // Emit the declarations.
    for (const AttrOrTypeDef &def : defs) {
      DefGen gen(def);
      gen.emitDecl(declOs);
      llvm::append_range(includes, gen.getRequiredIncludes());
    }
  }
  bir::tblgen::emitIncludes(os, includes);
  os << declarations;
  for (const auto &def : defs)
    os << "MLIR_DECLARE_EXPLICIT_TYPE_ID(" << cppNamespace
       << "::" << def.getCppClassName() << ")\n";
  return false;
}

void DefGenerator::emitTypeDefList(ArrayRef<AttrOrTypeDef> defs) {
  llvm::IfDefEmitter scope(os, "GET_" + defType.upper() + "DEF_LIST");
  auto interleaveFn = [&](const AttrOrTypeDef &def) {
    os << def.getDialect().getCppNamespace() << "::" << def.getCppClassName();
  };
  llvm::interleave(defs, os, interleaveFn, ",\n");
  os << "\n";
}

bool DefGenerator::emitDefs() {
  llvm::emitSourceFileHeader((defType + "Def Definitions").str(), os, records);
  emitTypeDefList(defs);
  llvm::IfDefEmitter scope(os, "GET_" + defType.upper() + "DEF_CLASSES");
  for (const auto &def : defs) {
    StringRef cppNamespace = def.getDialect().getCppNamespace();
    {
      llvm::NamespaceEmitter ns(os, cppNamespace);
      DefGen(def).emitDef(os);
    }
    os << "MLIR_DEFINE_EXPLICIT_TYPE_ID(" << cppNamespace
       << "::" << def.getCppClassName() << ")\n";
  }
  return false;
}

static llvm::cl::opt<std::string>
    attrDialect("attrdefs-dialect",
                llvm::cl::desc("Generate attributes for this dialect"));
static GenRegistration genAttrDecls(
    "gen-attrdef-decls", "Generate AttrDef declarations",
    [](const RecordKeeper &records, raw_ostream &os) {
      return DefGenerator(records, os, "Attr", attrDialect).emitDecls();
    });
static GenRegistration genAttrDefs(
    "gen-attrdef-defs", "Generate AttrDef definitions",
    [](const RecordKeeper &records, raw_ostream &os) {
      return DefGenerator(records, os, "Attr", attrDialect).emitDefs();
    });

static llvm::cl::opt<std::string>
    typeDialect("typedefs-dialect",
                llvm::cl::desc("Generate types for this dialect"));
static GenRegistration genTypeDecls(
    "gen-typedef-decls", "Generate TypeDef declarations",
    [](const RecordKeeper &records, raw_ostream &os) {
      return DefGenerator(records, os, "Type", typeDialect).emitDecls();
    });
static GenRegistration genTypeDefs(
    "gen-typedef-defs", "Generate TypeDef definitions",
    [](const RecordKeeper &records, raw_ostream &os) {
      return DefGenerator(records, os, "Type", typeDialect).emitDefs();
    });
