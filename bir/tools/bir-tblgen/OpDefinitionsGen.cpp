//===- OpDefinitionsGen.cpp - Instruction generator -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "CppGenUtilities.h"
#include "OpFormatGen.h"
#include "mlir/TableGen/Builder.h"
#include "mlir/TableGen/Class.h"
#include "mlir/TableGen/CodeGenHelpers.h"
#include "mlir/TableGen/Format.h"
#include "mlir/TableGen/GenInfo.h"
#include "mlir/TableGen/Interfaces.h"
#include "mlir/TableGen/Operator.h"
#include "mlir/TableGen/Property.h"
#include "mlir/TableGen/SideEffects.h"
#include "mlir/TableGen/Trait.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/FormatVariadic.h"
#include "llvm/TableGen/CodeGenHelpers.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using namespace mlir::tblgen;
using llvm::formatv;
using llvm::IfDefEmitter;
using llvm::NamespaceEmitter;
using llvm::PrintFatalError;
using llvm::Record;
using llvm::RecordKeeper;

bool bir::tblgen::hasProperties(const Operator &op) {
  return op.getNumCoreAttributes() ||
         op.getTrait("::mlir::OpTrait::AttrSizedOperandSegments") ||
         op.getTrait("::mlir::OpTrait::AttrSizedResultSegments");
}

namespace {
class OpClass : public Class {
public:
  explicit OpClass(StringRef name)
      : Class(name), parent(addParent("::bir::Op")) {
    parent.addTemplateParam(name);
    declare<VisibilityDeclaration>(Visibility::Public);
    declare<UsingDeclaration>("Op::Op");
  }

  void addTrait(const Twine &trait) { parent.addTemplateParam(trait.str()); }

private:
  ParentClass &parent;
};

/// Emit a typed view and its construction and verification hooks from ODS.
class OpEmitter {
public:
  explicit OpEmitter(const Operator &op);

  void emitDecl(raw_ostream &os, SmallVectorImpl<StringRef> &includes) const {
    llvm::append_range(includes, effectIncludes);
    {
      NamespaceEmitter ns(os, "detail");
      genericAdaptorBase.writeDeclTo(os);
    }
    bir::tblgen::emitSummaryAndDescComments(os, op.getSummary(),
                                            op.getDescription());
    opClass.writeDeclTo(os);
  }
  void emitDef(raw_ostream &os) const { opClass.writeDefTo(os); }

private:
  void genTraits();
  void genSideEffectInterfaceMethods();
  void genOpInterfaceMethods(const InterfaceTrait &trait);
  void genPropertiesSupport();
  void genAttributeAccessors();
  void genPopulateDefaultAttributes();
  void genNamedAccessors();
  void genBuilder();
  void genDefaultBuilder(bool inferTypes);
  void genCreate(ArrayRef<MethodParameter> params);
  void genVerifier();

  const Operator &op;
  Class genericAdaptorBase;
  OpClass opClass;
  SmallVector<StringRef> effectIncludes;
};
} // namespace

OpEmitter::OpEmitter(const Operator &op)
    : op(op), genericAdaptorBase(op.getGenericAdaptorName() + "Base"),
      opClass(op.getCppClassName()) {
  if (op.getNumVariadicSuccessors() &&
      (op.getNumVariadicSuccessors() != 1 ||
       !op.getSuccessor(op.getNumSuccessors() - 1).isVariadic()))
    PrintFatalError(op.getLoc(),
                    "variadic successor must be the last successor");
  if (op.getNumVariadicRegions() &&
      (op.getNumVariadicRegions() != 1 ||
       !op.getRegion(op.getNumRegions() - 1).isVariadic()))
    PrintFatalError(op.getLoc(), "variadic region must be the last region");
  if (op.getNumNativeAttributes() != op.getNumAttributes())
    PrintFatalError(op.getLoc(), "derived attributes are not supported");
  const auto *sameVariadicSize =
      op.getTrait("::mlir::OpTrait::SameVariadicOperandSize");
  const auto *attrSizedOperands =
      op.getTrait("::mlir::OpTrait::AttrSizedOperandSegments");

  if (op.getNumVariableLengthOperands() > 1 && !sameVariadicSize &&
      !attrSizedOperands) {
    PrintFatalError(op.getLoc(), "op has multiple variadic operands but no "
                                 "specification over their sizes");
  }

  if (op.getNumVariableLengthOperands() < 2 && attrSizedOperands) {
    PrintFatalError(op.getLoc(), "op must have at least two variadic operands "
                                 "to use 'AttrSizedOperandSegments' trait");
  }

  if (attrSizedOperands && sameVariadicSize) {
    PrintFatalError(op.getLoc(),
                    "op cannot have both 'AttrSizedOperandSegments' and "
                    "'SameVariadicOperandSize' traits");
  }

  const auto *sameVariadicResultSize =
      op.getTrait("::mlir::OpTrait::SameVariadicResultSize");
  const auto *attrSizedResults =
      op.getTrait("::mlir::OpTrait::AttrSizedResultSegments");

  if (op.getNumVariableLengthResults() > 1 && !sameVariadicResultSize &&
      !attrSizedResults) {
    PrintFatalError(op.getLoc(), "op has multiple variadic results but no "
                                 "specification over their sizes");
  }

  if (op.getNumVariableLengthResults() < 2 && attrSizedResults) {
    PrintFatalError(op.getLoc(), "op must have at least two variadic results "
                                 "to use 'AttrSizedResultSegments' trait");
  }

  if (attrSizedResults && sameVariadicResultSize) {
    PrintFatalError(op.getLoc(),
                    "op cannot have both 'AttrSizedResultSegments' and "
                    "'SameVariadicResultSize' traits");
  }

  genTraits();
  genSideEffectInterfaceMethods();
  auto *method = opClass.addStaticMethod<Method::Constexpr>(
      "::llvm::StringLiteral", "getOperationName");
  method->body() << "  return ::llvm::StringLiteral(\"" << op.getOperationName()
                 << "\");";
  genPropertiesSupport();
  genAttributeAccessors();
  genPopulateDefaultAttributes();
  genNamedAccessors();
  genBuilder();
  genVerifier();
  if (op.hasAssemblyFormat()) {
    if (op.getDef().getValueAsBit("hasCustomAssemblyFormat"))
      PrintFatalError(
          op.getLoc(),
          "cannot specify both 'assemblyFormat' and 'hasCustomAssemblyFormat'");
    opClass.declare<UsingDeclaration>("Op::print");
    bir::tblgen::generateOpFormat(op, opClass);
  } else if (op.getDef().getValueAsBit("hasCustomAssemblyFormat")) {
    opClass.addMethod("::bir::ParseResult", "parse", Method::StaticDeclaration,
                      MethodParameter("::bir::OpAsmParser &", "parser"),
                      MethodParameter("::bir::InstructionState &", "result"));
    opClass.declare<UsingDeclaration>("Op::print");
    opClass.addMethod("void", "print", Method::Declaration,
                      MethodParameter("::bir::OpAsmPrinter &", "printer"));
  }
  if (op.getDef().getValueAsBit("hasVerifier"))
    opClass.addMethod("::llvm::LogicalResult", "verify", Method::Declaration);
  opClass.finalize();

  FmtContext ctx;
  ctx.addSubst("_cppClass", op.getCppClassName());
  opClass.declare<VisibilityDeclaration>(Visibility::Public);
  opClass.declare<ExtraClassDeclaration>(
      op.getExtraClassDeclaration(),
      tgfmtOrFatal(FmtOrigin::at(op.getLoc(), "extra class definition"),
                   op.getExtraClassDefinition(), ctx));
}

//===----------------------------------------------------------------------===//
// Traits and interfaces
//===----------------------------------------------------------------------===//

/// Add a size count trait to the given operation class.
static void addSizeCountTrait(OpClass &opClass, StringRef traitKind,
                              int numTotal, int numVariadic) {
  if (numVariadic != 0) {
    if (numTotal == numVariadic)
      opClass.addTrait("::bir::OpTrait::Variadic" + traitKind + "s");
    else
      opClass.addTrait("::bir::OpTrait::AtLeastN" + traitKind + "s<" +
                       Twine(numTotal - numVariadic) + ">::Impl");
    return;
  }
  switch (numTotal) {
  case 0:
    opClass.addTrait("::bir::OpTrait::Zero" + traitKind + "s");
    break;
  case 1:
    opClass.addTrait("::bir::OpTrait::One" + traitKind);
    break;
  default:
    opClass.addTrait("::bir::OpTrait::N" + traitKind + "s<" + Twine(numTotal) +
                     ">::Impl");
    break;
  }
}

void OpEmitter::genTraits() {
  addSizeCountTrait(opClass, "Result", op.getNumResults(),
                    op.getNumVariableLengthResults());
  if (op.getNumResults() == 1 && !op.getNumVariableLengthResults())
    opClass.addTrait("::bir::OpTrait::OneTypedResult<" +
                     op.getResult(0).constraint.getCppType() + ">::Impl");
  addSizeCountTrait(opClass, "Operand", op.getNumOperands(),
                    op.getNumVariableLengthOperands());

  // Structural traits must run before any verifier indexes into the operands.
  auto addNativeTrait = [&](const NativeTrait &trait) {
    std::string name = trait.getFullyQualifiedTraitName();
    StringRef suffix(name);
    if (suffix.consume_front("::mlir::OpTrait::"))
      opClass.addTrait("::bir::OpTrait::" + suffix);
    else
      opClass.addTrait(name);
  };
  for (const Trait &trait : op.getTraits())
    if (auto *native = dyn_cast<NativeTrait>(&trait))
      if (native->isStructuralOpTrait())
        addNativeTrait(*native);

  opClass.addTrait("::bir::OpTrait::OpInvariants");
  for (const Trait &trait : op.getTraits()) {
    if (auto *native = dyn_cast<NativeTrait>(&trait)) {
      if (!native->isStructuralOpTrait())
        addNativeTrait(*native);
    } else if (auto *iface = dyn_cast<InterfaceTrait>(&trait)) {
      opClass.addTrait(iface->getFullyQualifiedTraitName());
      if (iface->shouldDeclareMethods())
        genOpInterfaceMethods(*iface);
    }
  }
}

static bool hasDynamicIndices(Operator::const_value_range values) {
  return !values.empty() &&
         ((values.end() - 1)->isVariadicOfVariadic() ||
          llvm::any_of(llvm::make_range(values.begin(), values.end() - 1),
                       [](const NamedTypeConstraint &value) {
                         return value.isVariableLength();
                       }));
}

void OpEmitter::genSideEffectInterfaceMethods() {
  enum EffectKind { Operand, Result, Static };
  struct EffectLocation {
    /// The effect applied.
    SideEffect effect;

    /// The index if the kind is not static.
    unsigned index;

    /// The kind of the location.
    unsigned kind;
  };

  llvm::StringMap<SmallVector<EffectLocation, 1>> interfaceEffects;
  auto resolveDecorators = [&](Operator::var_decorator_range decorators,
                               unsigned index, unsigned kind) {
    for (auto decorator : decorators)
      if (SideEffect *effect = dyn_cast<SideEffect>(&decorator)) {
        opClass.addTrait(effect->getInterfaceTrait());
        llvm::append_range(effectIncludes, effect->getCppIncludes());
        interfaceEffects[effect->getBaseEffectName()].push_back(
            EffectLocation{*effect, index, kind});
      }
  };

  // Collect static effects, including empty sets such as NoMemoryEffect.
  for (const auto &trait : op.getTraits()) {
    const auto *opTrait = dyn_cast<tblgen::SideEffectTrait>(&trait);
    if (!opTrait)
      continue;
    auto &effects = interfaceEffects[opTrait->getBaseEffectName()];
    for (auto decorator : opTrait->getEffects())
      effects.push_back(EffectLocation{cast<SideEffect>(decorator),
                                       /*index=*/0, EffectKind::Static});
  }
  unsigned operand = 0;
  for (auto [i, arg] : llvm::enumerate(op.getArgs()))
    if (isa<NamedTypeConstraint *>(arg))
      resolveDecorators(op.getArgDecorators(i), operand++, EffectKind::Operand);
  for (unsigned i = 0, e = op.getNumResults(); i != e; ++i)
    resolveDecorators(op.getResultDecorators(i), i, EffectKind::Result);

  // The code used to add an effect instance.
  // {0}: The effect class.
  // {1}: Optional value.
  // {2}: Optional parameters attribute.
  // {3}: The side effect stage.
  // {4}: Does this side effect act on every single value of resource.
  // {5}: The resource class.
  const char *addEffectCode =
      "  effects.emplace_back({0}::get(), {1}{2}{3}, {4}, {5}::get());\n";

  for (auto &it : interfaceEffects) {
    // Generate the 'getEffects' method.
    std::string type = llvm::formatv("::llvm::SmallVectorImpl<::bir::"
                                     "SideEffects::EffectInstance<{0}>> &",
                                     it.first())
                           .str();
    auto *getEffects = opClass.addMethod("void", "getEffects",
                                         MethodParameter(type, "effects"));
    if (!getEffects)
      PrintFatalError(op.getLoc(), "duplicate getEffects method");
    auto &body = getEffects->body();

    // Add effect instances for each of the locations marked on the operation.
    for (auto &location : it.second) {
      StringRef effect = location.effect.getName();
      StringRef resource = location.effect.getResource();
      std::string parameters = location.effect.getParameters().str();
      if (!parameters.empty())
        parameters += ", ";
      int stage = (int)location.effect.getStage();
      bool effectOnFullRegion = (int)location.effect.getEffectOnfullRegion();
      if (location.kind == EffectKind::Static) {
        // A static instance has no attached value.
        body << llvm::formatv(addEffectCode, effect, "", parameters, stage,
                              effectOnFullRegion, resource)
                    .str();
        continue;
      }

      bool isOperand = location.kind == EffectKind::Operand;
      const auto &value = isOperand ? op.getOperand(location.index)
                                    : op.getResult(location.index);
      std::string index = std::to_string(location.index);
      if (hasDynamicIndices(isOperand ? op.getOperands() : op.getResults())) {
        auto range = formatv("getODS{0}IndexAndLength({1})",
                             isOperand ? "Operand" : "Result", index)
                         .str();
        body << "  for (unsigned idx = " << range << ".first, end = idx + "
             << range << ".second; idx < end; ++idx)\n  ";
        index = "idx";
      } else if (value.isVariableLength()) {
        body << "  for (unsigned idx = " << index
             << "; idx < getInstruction()->"
             << (isOperand ? "getNumOperands" : "getNumResults")
             << "(); ++idx)\n  ";
        index = "idx";
      }
      std::string argument =
          isOperand
              ? "&getInstruction()->getOpOperand(" + index + "), "
              : "::bir::Value(getInstruction()->getResult(" + index + ")), ";
      body << llvm::formatv(addEffectCode, effect, argument, parameters, stage,
                            effectOnFullRegion, resource);
    }
  }
}

void OpEmitter::genOpInterfaceMethods(const InterfaceTrait &trait) {
  Interface interface = trait.getInterface();
  auto overrides = trait.getAlwaysDeclaredMethods();
  llvm::StringSet<> usingNames;
  for (const InterfaceMethod &method : interface.getMethods()) {
    if (method.getBody())
      continue;
    if (method.getDefaultImplementation() &&
        !llvm::is_contained(overrides, method.getName())) {
      if (usingNames.insert(method.getName()).second)
        opClass.declare<UsingDeclaration>((trait.getFullyQualifiedTraitName() +
                                           "<" + op.getCppClassName() +
                                           ">::" + method.getName())
                                              .str());
      continue;
    }
    SmallVector<MethodParameter> params;
    for (const auto &arg : method.getArguments())
      params.emplace_back(arg.type, arg.name);
    auto props =
        method.isStatic() ? Method::StaticDeclaration : Method::Declaration;
    opClass.addMethod(method.getReturnType(), method.getName(), props,
                      std::move(params));
  }
}

//===----------------------------------------------------------------------===//
// Properties
//===----------------------------------------------------------------------===//

static void emitProperties(Class &genericAdaptorBase, const Operator &op,
                           ArrayRef<NamedProperty> properties) {
  if (!bir::tblgen::hasProperties(op)) {
    genericAdaptorBase.declare<UsingDeclaration>("Properties",
                                                 "::bir::EmptyProperties");
    return;
  }
  FmtContext fctx;
  std::string declarations = "  struct Properties {\n";
  llvm::raw_string_ostream os(declarations);
  std::string comparator =
      "    bool operator==(const Properties &rhs) const {\n"
      "      return \n";
  llvm::raw_string_ostream comparatorOs(comparator);
  for (const NamedProperty &namedProperty : properties) {
    StringRef name = namedProperty.name;
    if (name.empty())
      PrintFatalError(op.getLoc(), "missing name for property");
    std::string camelName =
        llvm::convertToCamelFromSnakeCase(name, /*capitalizeFirst=*/true);
    auto &prop = namedProperty.prop;
    // Generate the data member using the storage type.
    os << "    using " << name << "Ty = " << prop.getStorageType() << ";\n"
       << "    " << name << "Ty " << name;
    if (prop.hasStorageTypeValueOverride())
      os << " = " << prop.getStorageTypeValueOverride();
    else if (prop.hasDefaultValue())
      os << " = "
         << tgfmtOrFatal(getConstraintFmtOrigin(prop, op, "default value"),
                         prop.getDefaultValue(), fctx);
    comparatorOs << "        rhs." << name << " == this->" << name << " &&\n";
    // Emit accessors using the interface type.
    const char *accessorFmt = R"decl(;
    {0} get{1}() const {
      auto &propStorage = this->{2};
      return {3};
    }
    void set{1}({0} propValue) {
      auto &propStorage = this->{2};
      {4};
    }
)decl";
    FmtContext fctx;
    os << formatv(
        accessorFmt, prop.getInterfaceType(), camelName, name,
        tgfmtOrFatal(getConstraintFmtOrigin(prop, op, "property template"),
                     prop.getConvertFromStorageCall(),
                     fctx.addSubst("_storage", "propStorage")),
        tgfmtOrFatal(getConstraintFmtOrigin(prop, op, "property template"),
                     prop.getAssignToStorageCall(),
                     fctx.addSubst("_value", "propValue")
                         .addSubst("_storage", "propStorage")));
  }
  comparatorOs << "        true;\n    }\n"
                  "    bool operator!=(const Properties &rhs) const {\n"
                  "      return !(*this == rhs);\n"
                  "    }\n";
  os << comparator;
  os << "  };\n";
  genericAdaptorBase.declare<ExtraClassDeclaration>(std::move(declarations));
}

void OpEmitter::genPropertiesSupport() {
  genericAdaptorBase.declare<VisibilityDeclaration>(Visibility::Public);
  SmallVector<NamedProperty, 2> properties(op.getProperties().begin(),
                                           op.getProperties().end());
  auto makeProperty = [&](StringRef storageType) {
    return Property(
        /*maybeDef=*/nullptr,
        /*summary=*/"",
        /*description=*/"",
        /*storageType=*/storageType,
        /*interfaceType=*/"::llvm::ArrayRef<int32_t>",
        /*convertFromStorageCall=*/"$_storage",
        /*assignToStorageCall=*/
        "::llvm::copy($_value, $_storage.begin())",
        /*convertToAttributeCall=*/
        "return ::bir::DenseI32ArrayAttr::get($_ctxt, $_storage);",
        /*convertFromAttributeCall=*/
        R"(
              auto sizes = ::llvm::dyn_cast<::bir::DenseI32ArrayAttr>($_attr);
              if (!sizes || sizes.asArrayRef().size() != $_storage.size())
                return $_diag() << "expected " << $_storage.size() << " segment sizes";
              ::llvm::copy(sizes.asArrayRef(), $_storage.begin());
              return ::llvm::success();
            )",
        /*parserCall=*/"",
        /*optionalParserCall=*/"",
        /*printerCall=*/
        "$_printer << ::bir::DenseI32ArrayAttr::get($_ctxt, $_storage)",
        /*readFromMlirBytecodeCall=*/"",
        /*writeToMlirBytecodeCall=*/"",
        /*hashPropertyCall=*/
        "::llvm::hash_combine_range(std::begin($_storage), "
        "std::end($_storage));",
        /*StringRef defaultValue=*/"",
        /*storageTypeValueOverride=*/"{}");
  };

  std::string operandSegmentsSizeStorage, resultSegmentsSizeStorage;
  if (op.getTrait("::mlir::OpTrait::AttrSizedOperandSegments")) {
    operandSegmentsSizeStorage =
        formatv("std::array<int32_t, {0}>", op.getNumOperands());
    properties.push_back(
        {"operandSegmentSizes", makeProperty(operandSegmentsSizeStorage)});
  }
  if (op.getTrait("::mlir::OpTrait::AttrSizedResultSegments")) {
    resultSegmentsSizeStorage =
        formatv("std::array<int32_t, {0}>", op.getNumResults());
    properties.push_back(
        {"resultSegmentSizes", makeProperty(resultSegmentsSizeStorage)});
  }
  emitProperties(genericAdaptorBase, op, properties);
  genericAdaptorBase.finalize();
  opClass.declare<UsingDeclaration>("Properties",
                                    "detail::" + op.getGenericAdaptorName() +
                                        "Base::Properties");
  if (!bir::tblgen::hasProperties(op))
    return;

  auto &printMethod =
      opClass
          .addMethod("void", "printProperties",
                     MethodParameter("::bir::OpAsmPrinter &", "printer"))
          ->body();
  printMethod << "  printer << \" <{\";\n";
  for (auto [index, named] : llvm::enumerate(properties)) {
    FmtContext ctx;
    ctx.addSubst("_printer", "printer")
        .addSubst("_storage", "getProperties()." + named.name)
        .addSubst("_ctxt", "getContext()");
    printMethod << "  printer << \"" << (index ? ", " : "") << named.name
                << " = \";\n  "
                << tgfmtOrFatal(getConstraintFmtOrigin(named.prop, op,
                                                       "property printer"),
                                named.prop.getPrinterCall(), ctx)
                << ";\n";
  }
  printMethod << "  printer << \"}>\";";

  auto &setMethod =
      opClass
          .addMethod("::llvm::LogicalResult", "setPropertiesFromAttr",
                     MethodParameter("::bir::DictionaryAttr", "dict"))
          ->body();
  setMethod << "  ::bir::NamedAttrList attrs(dict.getValue());\n"
            << "  Properties properties{};\n";
  for (const NamedProperty &named : properties) {
    FmtContext ctx;
    ctx.addSubst("_attr", "attr")
        .addSubst("_storage", "properties." + named.name)
        .addSubst("_diag", "[&]() { return emitOpError(); }")
        .withBuilder("::bir::Builder(getContext())");
    setMethod << "  if (auto attr = attrs.erase(\"" << named.name << "\")) {\n"
              << "    auto convert = [&]() -> ::llvm::LogicalResult {\n"
              << tgfmtOrFatal(getConstraintFmtOrigin(named.prop, op,
                                                     "property conversion"),
                              named.prop.getConvertFromAttributeCall(), ctx)
              << "\n    };\n"
              << "    if (::llvm::failed(convert()))\n"
              << "      return ::llvm::failure();\n"
              << "  }";
    if (!named.prop.hasDefaultValue())
      setMethod << " else {\n    return emitOpError(\"requires property '"
                << named.name << "'\");\n  }";
    setMethod << "\n";
  }
  setMethod << R"(
  if (!attrs.empty())
    return emitOpError("unknown property '") << attrs.begin()->getName().getValue() << "'";
  getProperties() = std::move(properties);
  return ::llvm::success();)";

  auto &hashMethod =
      opClass
          .addStaticMethod("::llvm::hash_code", "computePropertiesHash",
                           MethodParameter("const Properties &", "prop"))
          ->body();
  for (const NamedProperty &namedProperty : properties) {
    const Property &prop = namedProperty.prop;
    StringRef name = namedProperty.name;
    auto getter = op.getGetterName(name);
    auto setter = op.getSetterName(name);
    auto *get = opClass.addInlineMethod(prop.getInterfaceType(), getter);
    std::string arg = "new" + llvm::convertToCamelFromSnakeCase(name, true);
    auto *set = opClass.addInlineMethod(
        "void", setter, MethodParameter(prop.getInterfaceType(), arg));
    if (!get || !set)
      PrintFatalError(op.getLoc(), "duplicate accessor for property " + name);
    get->body() << formatv("  return getProperties().{0}();", getter);
    set->body() << formatv("  getProperties().{0}({1});", setter, arg);

    if (prop.getHashPropertyCall().empty())
      continue;
    FmtContext ctx;
    hashMethod << formatv(
        R"decl(
  auto hash_{0}_ = [] (const auto &propStorage) -> llvm::hash_code {{
    using ::llvm::hash_value;
    return {1};
  };
)decl",
        name,
        tgfmtOrFatal(getConstraintFmtOrigin(prop, op, "property template"),
                     prop.getHashPropertyCall(),
                     ctx.addSubst("_storage", "propStorage")));
  }
  hashMethod << "  using llvm::hash_value;\n"
             << "  return llvm::hash_combine(";
  llvm::interleaveComma(properties, hashMethod, [&](const NamedProperty &prop) {
    if (!prop.prop.getHashPropertyCall().empty())
      hashMethod << "\n    hash_" << prop.name << "_(prop." << prop.name << ")";
    else
      hashMethod << "\n    hash_value(prop." << prop.name << ")";
  });
  hashMethod << ");";
}

//===----------------------------------------------------------------------===//
// Attributes
//===----------------------------------------------------------------------===//

void OpEmitter::genPopulateDefaultAttributes() {
  // All done if no attributes, except optional ones, have default values.
  if (llvm::all_of(op.getAttributes(), [](const NamedAttribute &named) {
        return !named.attr.hasDefaultValue() || named.attr.isOptional();
      }))
    return;

  SmallVector<MethodParameter> paramList;
  paramList.emplace_back("::bir::InstructionName", "opName");
  paramList.emplace_back("::bir::NamedAttrList &", "attrs");
  auto *m = opClass.addStaticMethod("void", "populateDefaultAttrs", paramList);
  auto &body = m->body();
  body.indent();
  body << "::bir::Builder odsBuilder(opName.getContext());\n";
  for (const NamedAttribute &namedAttr : op.getAttributes()) {
    auto &attr = namedAttr.attr;
    if (!attr.hasDefaultValue() || attr.isOptional())
      continue;
    StringRef name = namedAttr.name;
    FmtContext fctx;
    fctx.withBuilder("odsBuilder");
    body << "if (!attrs.get(\"" << name << "\"))\n"
         << "  attrs.append(\"" << name << "\", "
         << tgfmtOrFatal(
                getConstraintFmtOrigin(attr, op, "attribute constant builder"),
                attr.getConstBuilderTemplate(), fctx,
                tgfmtOrFatal(getConstraintFmtOrigin(attr, op, "default value"),
                             attr.getDefaultValue(), fctx))
         << ");\n";
  }
}

void OpEmitter::genAttributeAccessors() {
  for (const auto &named : op.getAttributes()) {
    const auto &attr = named.attr;
    if (attr.hasDefaultValue() && !attr.isConstBuildable())
      PrintFatalError(op.getLoc(),
                      "default-valued attribute requires a constant builder");
    std::string getter = op.getGetterName(named.name);
    std::string setter = op.getSetterName(named.name);
    auto *rawGetter = opClass.addMethod(attr.getStorageType(), getter + "Attr",
                                        Method::ConstInline);
    auto *valueGetter =
        opClass.addMethod(attr.getReturnType(), getter, Method::ConstInline);
    auto *rawSetter =
        opClass.addInlineMethod("void", setter + "Attr",
                                MethodParameter(attr.getStorageType(), "attr"));
    if (!rawGetter || !valueGetter || !rawSetter)
      PrintFatalError(op.getLoc(),
                      "duplicate accessor for attribute " + named.name);
    rawGetter->body() << "  return getInstruction()->getAttrOfType<"
                      << attr.getStorageType() << ">(\"" << named.name
                      << "\");";
    FmtContext ctx;
    valueGetter->body() << "  auto attr = " << getter << "Attr();\n";
    ctx.withBuilder("::bir::Builder(getContext())");
    if (attr.hasDefaultValue() && attr.isOptional()) {
      std::string defaultValue = tgfmtOrFatal(
          getConstraintFmtOrigin(attr, op, "attribute constant builder"),
          attr.getConstBuilderTemplate(), ctx,
          tgfmtOrFatal(getConstraintFmtOrigin(attr, op, "default value"),
                       attr.getDefaultValue(), ctx));
      valueGetter->body() << "    if (!attr)\n      return "
                          << tgfmtOrFatal(getConstraintFmtOrigin(
                                              attr, op, "attribute template"),
                                          attr.getConvertFromStorageCall(),
                                          ctx.withSelf(defaultValue))
                          << ";\n";
    }
    ctx.withSelf("attr");
    valueGetter->body() << "  return "
                        << tgfmtOrFatal(getConstraintFmtOrigin(
                                            attr, op, "attribute conversion"),
                                        attr.getConvertFromStorageCall(), ctx)
                        << ";";
    rawSetter->body() << "  getInstruction()->setAttr(\"" << named.name
                      << "\", attr);";
    if (attr.isOptional()) {
      auto *remove = opClass.addInlineMethod(
          "::bir::Attribute", "remove" + getter.substr(3) + "Attr");
      if (!remove)
        PrintFatalError(op.getLoc(),
                        "duplicate remover for attribute " + named.name);
      remove->body() << "  return getInstruction()->removeAttr(\"" << named.name
                     << "\");";
    }
  }
}

//===----------------------------------------------------------------------===//
// Operands and results
//===----------------------------------------------------------------------===//

/// The logic to calculate the actual value range for a declared operand/result
/// of an op with variadic operands/results. Note that this logic is not for
/// general use; it assumes all variadic operands/results must have the same
/// number of values.
///
/// {0}: The list of whether each declared operand/result is variadic.
/// {1}: The total number of non-variadic operands/results.
/// {2}: The total number of variadic operands/results.
/// {3}: The total number of actual values.
/// {4}: "operand" or "result".
static const char *const sameVariadicSizeValueRangeCalcCode = R"(
  bool isVariadic[] = {{{0}};
  int prevVariadicCount = 0;
  for (unsigned i = 0; i < index; ++i)
    if (isVariadic[i]) ++prevVariadicCount;

  // Calculate how many dynamic values a static variadic {4} corresponds to.
  // This assumes all static variadic {4}s have the same dynamic value count.
  int variadicSize = ({3} - {1}) / {2};
  // `index` passed in as the parameter is the static index which counts each
  // {4} (variadic or not) as size 1. So here for each previous static variadic
  // {4}, we need to offset by (variadicSize - 1) to get where the dynamic
  // value pack for this static {4} starts.
  int start = index + (variadicSize - 1) * prevVariadicCount;
  int size = isVariadic[index] ? variadicSize : 1;
  return {{start, size};
)";

/// The logic to calculate the actual value range for a declared operand/result
/// of an op with variadic operands/results. Note that this logic is assumes
/// the op has an attribute specifying the size of each operand/result segment
/// (variadic or not).
static const char *const attrSizedSegmentValueRangeCalcCode = R"(
  unsigned start = 0;
  for (unsigned i = 0; i < index; ++i)
    start += sizeAttr[i];
  return {start, sizeAttr[index]};
)";

// Generates the code to compute the start and end index of an operand or result
// range.
template <typename RangeT>
static void generateValueRangeStartAndEnd(
    Class &opClass, bool isGenericAdaptorBase, StringRef methodName,
    int numVariadic, int numNonVariadic, StringRef rangeSizeCall,
    bool hasAttrSegmentSize, StringRef sizeAttrInit, RangeT &&odsValues) {

  SmallVector<MethodParameter> parameters{MethodParameter("unsigned", "index")};
  if (isGenericAdaptorBase) {
    parameters.emplace_back("unsigned", "odsOperandsSize");
    // The range size is passed per parameter for generic adaptor bases as
    // using the rangeSizeCall would require the operands, which are not
    // accessible in the base class.
    rangeSizeCall = "odsOperandsSize";
  }

  // The method is trivial if the operation does not have any variadic operands.
  // In that case, make sure to generate it in-line.
  auto *method = opClass.addMethod("std::pair<unsigned, unsigned>", methodName,
                                   numVariadic == 0 ? Method::Properties::Inline
                                                    : Method::Const,
                                   parameters);
  if (!method)
    return;
  auto &body = method->body();
  if (numVariadic == 0) {
    body << "  return {index, 1};\n";
  } else if (hasAttrSegmentSize) {
    body << sizeAttrInit << attrSizedSegmentValueRangeCalcCode;
  } else {
    // Because the op can have arbitrarily interleaved variadic and non-variadic
    // operands, we need to embed a list in the "sink" getter method for
    // calculation at run-time.
    SmallVector<StringRef, 4> isVariadic;
    isVariadic.reserve(llvm::size(odsValues));
    for (auto &it : odsValues)
      isVariadic.push_back(it.isVariableLength() ? "true" : "false");
    std::string isVariadicList = llvm::join(isVariadic, ", ");
    body << formatv(sameVariadicSizeValueRangeCalcCode, isVariadicList,
                    numNonVariadic, numVariadic, rangeSizeCall, "operand");
  }
}

void OpEmitter::genNamedAccessors() {
  auto genAccessors = [&](Operator::const_value_range values, bool isOperand) {
    bool dynamic = hasDynamicIndices(values);
    StringRef kind = isOperand ? "Operand" : "Result";
    if (dynamic) {
      unsigned numVariadic = isOperand ? op.getNumVariableLengthOperands()
                                       : op.getNumVariableLengthResults();
      bool attrSized =
          op.getTrait(("::mlir::OpTrait::AttrSized" + kind + "Segments").str());
      auto indexGetter = ("getODS" + kind + "IndexAndLength").str();
      generateValueRangeStartAndEnd(
          opClass, false, indexGetter, numVariadic,
          llvm::range_size(values) - numVariadic,
          ("getInstruction()->getNum" + kind + "s()").str(), attrSized,
          ("  auto &sizeAttr = getProperties()." + kind.lower() +
           "SegmentSizes;\n"),
          values);
      auto *method = opClass.addMethod(
          ("::bir::" + kind + "Range").str(), ("getODS" + kind + "s").str(),
          Method::Const, MethodParameter("unsigned", "index"));
      method->body() << "  auto [start, length] = " << indexGetter
                     << "(index);\n"
                     << "  return getInstruction()->get" << kind
                     << "s().slice(start, length);";
    }
    for (auto [i, value] : llvm::enumerate(values)) {
      if (value.name.empty())
        continue;
      std::string getter = op.getGetterName(value.name);
      if (value.isVariadicOfVariadic()) {
        auto segmentAttr = op.getGetterName(
            value.constraint.getVariadicOfVariadicSegmentSizeAttr());
        auto *method =
            opClass.addInlineMethod("::bir::OperandRangeRange", getter);
        if (!method)
          PrintFatalError(op.getLoc(), "duplicate getter " + getter);
        method->body() << "  return getODSOperands(" << i << ").split("
                       << segmentAttr << "Attr());";
        continue;
      }
      if (dynamic) {
        std::string type =
            value.isVariadic()
                ? ("::bir::" + kind + "Range").str()
                : ("::bir::TypedValue<" + value.constraint.getCppType() + ">")
                      .str();
        auto *method = opClass.addMethod(type, getter, Method::ConstInline);
        if (!method)
          PrintFatalError(op.getLoc(), "duplicate getter " + getter);
        if (value.isVariadic())
          method->body() << "  return getODS" << kind << "s(" << i << ");";
        else {
          method->body() << "  auto range = getODS" << kind << "s(" << i
                         << ");\n";
          if (value.isOptional())
            method->body() << "  if (range.empty()) return {};\n";
          method->body() << "  return ::llvm::cast<" << type
                         << ">(range.front());";
          if (isOperand && !value.isOptional()) {
            auto *mut = opClass.addInlineMethod("::bir::OpOperand &",
                                                getter + "Mutable");
            if (!mut)
              PrintFatalError(op.getLoc(),
                              "duplicate mutable getter " + getter);
            mut->body()
                << "  return "
                   "getInstruction()->getOpOperand(getODSOperandIndexAndLength("
                << i << ").first);";
          }
        }
        continue;
      }
      if (value.isVariadic()) {
        auto *method = opClass.addMethod(isOperand ? "::bir::OperandRange"
                                                   : "::bir::ResultRange",
                                         getter, Method::ConstInline);
        if (!method)
          PrintFatalError(op.getLoc(), "duplicate getter " + getter);
        method->body() << "  return getInstruction()->"
                       << (isOperand ? "getOperands" : "getResults")
                       << "().drop_front(" << i << ");";
        continue;
      }
      auto type =
          ("::bir::TypedValue<" + value.constraint.getCppType() + ">").str();
      auto *method = opClass.addMethod(type, getter, Method::ConstInline);
      if (!method)
        PrintFatalError(op.getLoc(), "duplicate getter " + getter);
      if (value.isOptional())
        method->body() << "  if (getInstruction()->"
                       << (isOperand ? "getNumOperands" : "getNumResults")
                       << "() == " << i << ") return {};\n";
      method->body() << "  return ::llvm::cast<" << type
                     << ">(getInstruction()->"
                     << (isOperand ? "getOperand" : "getResult") << "(" << i
                     << "));";
      if (isOperand && !value.isOptional()) {
        auto *mut =
            opClass.addInlineMethod("::bir::OpOperand &", getter + "Mutable");
        if (!mut)
          PrintFatalError(op.getLoc(), "duplicate mutable getter " + getter);
        mut->body() << "  return getInstruction()->getOpOperand(" << i << ");";
      }
    }
  };
  genAccessors(op.getOperands(), /*isOperand=*/true);
  genAccessors(op.getResults(), /*isOperand=*/false);
  unsigned numSuccessors = op.getNumSuccessors();
  for (unsigned i = 0; i < numSuccessors; ++i) {
    const NamedSuccessor &successor = op.getSuccessor(i);
    if (successor.name.empty())
      continue;
    std::string name = op.getGetterName(successor.name);
    // Generate the accessors for a variadic successor list.
    if (successor.isVariadic()) {
      auto *m = opClass.addInlineMethod("::bir::SuccessorRange", name);
      if (!m)
        PrintFatalError(op.getLoc(), "duplicate getter " + name);
      m->body() << formatv("  return (*this)->getSuccessors().drop_front({0});",
                           i);
      continue;
    }

    auto *m = opClass.addInlineMethod("::bir::Block *", name);
    if (!m)
      PrintFatalError(op.getLoc(), "duplicate getter " + name);
    m->body() << formatv("  return (*this)->getSuccessor({0});", i);
  }

  for (auto [i, region] : llvm::enumerate(op.getRegions())) {
    if (region.name.empty())
      continue;
    std::string getter = op.getGetterName(region.name);
    // Generate the accessors for a variadic region.
    if (region.isVariadic()) {
      auto *m = opClass.addInlineMethod("::bir::MutableArrayRef<::bir::Region>",
                                        getter);
      if (!m)
        PrintFatalError(op.getLoc(), "duplicate getter " + getter);
      m->body() << formatv("  return (*this)->getRegions().drop_front({0});",
                           i);
      continue;
    }

    auto *method =
        opClass.addMethod("::bir::Region &", getter, Method::ConstInline);
    if (!method)
      PrintFatalError(op.getLoc(), "duplicate getter " + getter);
    method->body() << "  return getInstruction()->getRegion(" << i << ");";
  }
}

//===----------------------------------------------------------------------===//
// Builders
//===----------------------------------------------------------------------===//

void OpEmitter::genCreate(ArrayRef<MethodParameter> params) {
  SmallVector<MethodParameter> createParams;
  createParams.emplace_back("::bir::OpBuilder &", "odsBuilder");
  llvm::append_range(createParams, params.drop_front(2));
  auto *implicit =
      opClass.addStaticMethod(op.getCppClassName(), "create", createParams);
  if (!implicit)
    PrintFatalError(op.getLoc(), "duplicate create signature");
  implicit->body() << "  return create(odsBuilder, odsBuilder.getLoc()";
  for (const auto &param : params.drop_front(2))
    implicit->body() << ", " << param.getName();
  implicit->body() << ");";

  createParams.insert(createParams.begin() + 1,
                      MethodParameter("::bir::Location", "odsLoc"));
  auto *method = opClass.addStaticMethod(op.getCppClassName(), "create",
                                         std::move(createParams));
  if (!method)
    PrintFatalError(op.getLoc(), "duplicate create signature");
  auto &body = method->body();
  body << "  ::bir::InstructionState odsState(odsLoc, "
          "::bir::InstructionName::get<"
       << op.getCppClassName() << ">(odsLoc.getContext()));\n";
  if (bir::tblgen::hasProperties(op))
    body << "  Properties properties{};\n  "
            "odsState.useProperties(properties);\n";
  body << "  build(odsBuilder, odsState";
  for (const auto &param : params.drop_front(2))
    body << ", " << param.getName();
  body << ");\n  return ::llvm::cast_if_present<" << op.getCppClassName()
       << ">(odsBuilder.create(odsState));";
}

void OpEmitter::genDefaultBuilder(bool inferTypes) {
  SmallVector<MethodParameter> params;
  params.emplace_back("::bir::OpBuilder &", "odsBuilder");
  params.emplace_back("::bir::InstructionState &", "odsState");

  if (inferTypes && op.getNumVariableLengthResults())
    return;
  SmallVector<std::string> types;
  FmtContext ctx;
  ctx.withBuilder("odsBuilder");
  for (auto [index, result] : llvm::enumerate(op.getResults())) {
    if (!inferTypes) {
      auto name = result.name.empty() ? "odsResultType" + std::to_string(index)
                                      : result.name.str();
      params.emplace_back(result.isVariadic() ? "::llvm::ArrayRef<::bir::Type>"
                                              : "::bir::Type",
                          name);
      types.push_back(std::move(name));
    } else if (op.getTrait("::bir::OpTrait::SameOperandsAndResultType") &&
               op.getNumOperands() && !op.getOperand(0).isVariableLength()) {
      types.emplace_back("odsState.operands.front().getType()");
    } else if (auto builder = result.constraint.getBuilderCall()) {
      types.push_back(tgfmtOrFatal(
          getConstraintFmtOrigin(result.constraint, op, "type builder"),
          *builder, ctx));
    } else {
      return;
    }
  }

  int defaultStart = op.getNumArgs();
  while (defaultStart && !op.getNumVariadicRegions() &&
         !op.getNumSuccessors()) {
    auto arg = op.getArg(defaultStart - 1);
    if (auto *attr = dyn_cast_if_present<tblgen::NamedAttribute *>(arg)) {
      if (!attr->attr.isOptional() && !attr->attr.hasDefaultValue())
        break;
      --defaultStart;
      continue;
    }
    if (auto *operand = dyn_cast_if_present<NamedTypeConstraint *>(arg)) {
      if (!operand->isOptional())
        break;
      --defaultStart;
      continue;
    }
    auto *prop = dyn_cast_if_present<NamedProperty *>(arg);
    if (!prop || !prop->prop.hasDefaultValue())
      break;
    --defaultStart;
  }
  SmallVector<std::string> operands;
  for (auto [index, arg] : llvm::enumerate(op.getArgs())) {
    if (auto *prop = dyn_cast_if_present<NamedProperty *>(arg)) {
      StringRef init = index >= unsigned(defaultStart)
                           ? prop->prop.getDefaultValue()
                           : StringRef();
      params.emplace_back(prop->prop.getInterfaceType(), prop->name, init,
                          prop->prop.hasDefaultValue());
      continue;
    }
    if (auto *attr = dyn_cast_if_present<tblgen::NamedAttribute *>(arg)) {
      params.emplace_back(attr->attr.getStorageType(), attr->name,
                          index >= unsigned(defaultStart) ? "{}" : "",
                          attr->attr.isOptional());
      continue;
    }
    auto &operand = *cast<NamedTypeConstraint *>(arg);
    auto name = operand.name.empty()
                    ? "odsOperand" + std::to_string(operands.size())
                    : operand.name.str();
    params.emplace_back(
        operand.isVariadic() ? "::bir::ValueRange" : "::bir::Value", name,
        index >= unsigned(defaultStart) ? "{}" : "", operand.isOptional());
    operands.push_back(std::move(name));
  }
  for (const NamedSuccessor &succ : op.getSuccessors())
    params.emplace_back(
        succ.isVariadic() ? "::bir::BlockRange" : "::bir::Block *", succ.name);
  for (const NamedRegion &region : op.getRegions())
    if (region.isVariadic())
      params.emplace_back("unsigned",
                          llvm::formatv("{0}Count", region.name).str());
  auto *method = opClass.addStaticMethod("void", "build", params);
  if (!method)
    return;
  auto &body = method->body();
  for (auto [i, operand] : llvm::enumerate(operands)) {
    if (op.getOperand(i).isOptional())
      body << "  if (" << operand << ")\n  ";
    body << "  odsState.addOperands(" << operand << ");\n";
  }
  for (const auto &attr : op.getAttributes()) {
    if (attr.attr.isOptional() || attr.attr.hasDefaultValue())
      body << "  if (" << attr.name << ")\n  ";
    body << "  odsState.addAttribute(\"" << attr.name << "\", " << attr.name
         << ");\n";
  }
  if (bir::tblgen::hasProperties(op)) {
    body << "  auto &odsProperties = "
            "odsState.getOrAddProperties<Properties>();\n";
    for (const auto &namedProp : op.getProperties())
      body << formatv("  odsProperties.{0}({1});\n",
                      op.getSetterName(namedProp.name), namedProp.name);
  }
  auto emitSegmentSizes = [&](StringRef name,
                              Operator::const_value_range values,
                              ArrayRef<std::string> args) {
    body << "  odsProperties." << name << " = {";
    llvm::interleaveComma(llvm::enumerate(values), body, [&](auto it) {
      auto &value = it.value();
      if (value.isVariadic())
        body << "static_cast<int32_t>(" << args[it.index()] << ".size())";
      else if (value.isOptional())
        body << "(" << args[it.index()] << " ? 1 : 0)";
      else
        body << "1";
    });
    body << "};\n";
  };
  if (op.getTrait("::mlir::OpTrait::AttrSizedOperandSegments"))
    emitSegmentSizes("operandSegmentSizes", op.getOperands(), operands);
  if (op.getTrait("::mlir::OpTrait::AttrSizedResultSegments"))
    emitSegmentSizes("resultSegmentSizes", op.getResults(), types);
  for (auto [i, type] : llvm::enumerate(types)) {
    if (op.getResult(i).isOptional())
      body << "  if (" << type << ")\n  ";
    body << "  odsState.addTypes(" << type << ");\n";
  }
  for (const NamedRegion &region : op.getRegions()) {
    if (region.isVariadic())
      body << formatv("  for (unsigned i = 0; i < {0}Count; ++i)\n  ",
                      region.name);
    body << "  odsState.addRegion();\n";
  }
  for (const NamedSuccessor &succ : op.getSuccessors())
    body << "  odsState.addSuccessors(" << succ.name << ");\n";
  genCreate(params);
}

void OpEmitter::genBuilder() {
  for (const auto &builder : op.getBuilders()) {
    SmallVector<MethodParameter> params;
    params.emplace_back("::bir::OpBuilder &", "odsBuilder");
    params.emplace_back("::bir::InstructionState &", "odsState");
    FmtContext ctx;
    ctx.withBuilder("odsBuilder").addSubst("_state", "odsState");
    for (auto [index, param] : llvm::enumerate(builder.getParameters())) {
      auto name = param.getName() ? param.getName()->str()
                                  : "odsArg" + std::to_string(index);
      auto init =
          tgfmtOrFatal(FmtOrigin::at(op.getLoc(), "builder parameter default"),
                       param.getDefaultValue().value_or(""), ctx);
      params.emplace_back(param.getCppType(), name, init);
    }
    auto body = builder.getBody();
    auto props = body ? Method::Static : Method::StaticDeclaration;
    auto *method = opClass.addMethod("void", "build", props, params);
    if (!method)
      PrintFatalError(op.getLoc(), "duplicate builder signature");
    if (body)
      method->body() << tgfmtOrFatal(FmtOrigin::at(op.getLoc(), "builder body"),
                                     *body, ctx);
    genCreate(params);
  }
  if (op.skipDefaultBuilders())
    return;
  genDefaultBuilder(/*inferTypes=*/false);
  if (op.getNumResults())
    genDefaultBuilder(/*inferTypes=*/true);
}

//===----------------------------------------------------------------------===//
// Verification
//===----------------------------------------------------------------------===//

void OpEmitter::genVerifier() {
  auto *method =
      opClass.addMethod("::llvm::LogicalResult", "verifyInvariantsImpl");
  auto &body = method->body();
  FmtContext ctx;
  ctx.addSubst("_insn", "(*this)").addSubst("_raw_insn", "getInstruction()");
  ctx.withBuilder("::bir::Builder(getContext())");
  auto bindValues = [&](Operator::const_value_range values, StringRef getter) {
    for (auto [i, value] : llvm::enumerate(values)) {
      if (value.name.empty())
        continue;
      if (value.isVariableLength() || hasDynamicIndices(values))
        ctx.addSubst(value.name, op.getGetterName(value.name) + "()");
      else
        ctx.addSubst(value.name,
                     "getInstruction()->" + getter + "(" + Twine(i) + ")");
    }
  };
  bindValues(op.getOperands(), "getOperand");
  bindValues(op.getResults(), "getResult");

  unsigned numFixedSuccessors =
      op.getNumSuccessors() - op.getNumVariadicSuccessors();
  if (!op.getNumVariadicSuccessors() || numFixedSuccessors)
    body << "  if (getInstruction()->getNumSuccessors() "
         << (op.getNumVariadicSuccessors() ? "< " : "!= ") << numFixedSuccessors
         << ")\n    return emitOpError(\"expected "
         << (op.getNumVariadicSuccessors() ? "at least " : "")
         << numFixedSuccessors << " successor(s)\");\n";
  unsigned numFixedRegions = op.getNumRegions() - op.getNumVariadicRegions();
  if (!op.getNumVariadicRegions() || numFixedRegions)
    body << "  if (getInstruction()->getNumRegions() "
         << (op.getNumVariadicRegions() ? "< " : "!= ") << numFixedRegions
         << ")\n    return emitOpError(\"expected "
         << (op.getNumVariadicRegions() ? "at least " : "") << numFixedRegions
         << " region(s)\");\n";
  for (auto [i, region] : llvm::enumerate(op.getRegions())) {
    std::string expr = "getInstruction()->getRegion(" + std::to_string(i) + ")";
    if (!region.name.empty())
      ctx.addSubst(region.name, region.isVariadic()
                                    ? op.getGetterName(region.name) + "()"
                                    : expr);
    ctx.withSelf(region.isVariadic() ? "region" : expr);
    auto condition = tgfmtOrFatal(
        getConstraintFmtOrigin(region.constraint, op, "region predicate"),
        region.constraint.getConditionTemplate(), ctx);
    if (condition != "(true)" && condition != "true" && region.isVariadic())
      body << "  for (auto &region : getInstruction()->getRegions().drop_front("
           << i << "))\n  ";
    if (condition != "(true)" && condition != "true")
      body << "  if (!(" << condition << "))\n    return emitOpError(\"region #"
           << i << " must be " << escapeString(region.constraint.getSummary())
           << "\");\n";
  }

  for (const auto &attr : op.getAttributes())
    ctx.addSubst(attr.name, op.getGetterName(attr.name) + "Attr()");
  for (const NamedProperty &prop : op.getProperties())
    ctx.addSubst(prop.name, op.getGetterName(prop.name) + "()");
  for (const auto &named : op.getAttributes()) {
    const auto &attr = named.attr;
    body << "  {\n    auto attr = getInstruction()->getAttr(\"" << named.name
         << "\");\n";
    if (!attr.isOptional())
      body << "    if (!attr)\n      return emitOpError(\"requires attribute '"
           << named.name << "'\");\n";
    ctx.withSelf("attr");
    auto condition =
        tgfmtOrFatal(getConstraintFmtOrigin(attr, op, "attribute predicate"),
                     attr.getConditionTemplate(), ctx);
    body << "    if (attr && !(" << condition << "))\n"
         << "      return emitOpError(\"attribute '" << named.name
         << "' must be " << escapeString(attr.getSummary())
         << ", but got \") << attr;\n  }\n";
  }
  for (const NamedProperty &prop : op.getProperties()) {
    Pred predicate = prop.prop.getPredicate();
    if (predicate == Pred() || predicate.getCondition() == "true")
      continue;
    ctx.withSelf(op.getGetterName(prop.name) + "()");
    auto condition = tgfmtOrFatal(
        getConstraintFmtOrigin(prop.prop, op, "property predicate"),
        predicate.getCondition(), ctx);
    body << "  if (!(" << condition << "))\n    return emitOpError(\"property '"
         << prop.name << "' failed to satisfy constraint: "
         << escapeString(prop.prop.getSummary()) << "\");\n";
  }

  auto checkTypes = [&](Operator::const_value_range values, StringRef getter) {
    unsigned numVariadic = getter == "getOperand"
                               ? op.getNumVariableLengthOperands()
                               : op.getNumVariableLengthResults();
    if (numVariadic > 1 && op.getTrait(("::mlir::OpTrait::SameVariadic" +
                                        getter.drop_front(3) + "Size")
                                           .str()))
      body << "  if ((getInstruction()->getNum" << getter.drop_front(3)
           << "s() - " << llvm::range_size(values) - numVariadic << ") % "
           << numVariadic << " != 0)\n"
           << "    return emitOpError(\"expected equally sized variadic "
           << getter.drop_front(3).lower() << " groups\");\n";
    for (auto [i, value] : llvm::enumerate(values)) {
      StringRef kind = getter == "getOperand" ? "operand" : "result";
      StringRef count =
          getter == "getOperand" ? "getNumOperands" : "getNumResults";
      bool dynamic = hasDynamicIndices(values);
      auto range =
          formatv("getODS{0}IndexAndLength({1})", getter.drop_front(3), i)
              .str();
      if (value.isVariadicOfVariadic()) {
        auto name = value.constraint.getVariadicOfVariadicSegmentSizeAttr();
        body << "  if "
                "(::llvm::failed(::bir::OpTrait::impl::verifyValueSizeAttr("
                "getInstruction(), \""
             << name << "\", \"operand\", " << range << ".second, "
             << op.getGetterName(name) << "()))) return ::llvm::failure();\n";
      }
      if (dynamic && !value.isVariableLength())
        body << "  if (" << range
             << ".second != 1) return emitOpError(\"expected one " << kind
             << " in segment #" << i << "\");\n";
      if (dynamic && value.isOptional())
        body << "  if (" << range
             << ".second > 1) return emitOpError(\"expected at most one "
             << kind << " in segment #" << i << "\");\n";
      if (!dynamic && value.isOptional())
        body << "  if (getInstruction()->" << count << "() > " << i + 1
             << ")\n    return emitOpError(\"expected at most " << i + 1 << " "
             << kind << "(s)\");\n";
      if (!value.hasPredicate())
        continue;
      bool variable = dynamic || value.isVariableLength();
      std::string index = variable ? "odsIndex" : std::to_string(i);
      std::string type =
          ("getInstruction()->" + getter + "(" + index + ").getType()").str();
      ctx.withSelf(type);
      auto condition = tgfmtOrFatal(
          getConstraintFmtOrigin(value.constraint, op, "type predicate"),
          value.constraint.getConditionTemplate(), ctx);
      if (condition == "true")
        continue;
      if (dynamic)
        body << "  for (unsigned odsIndex = " << range
             << ".first, odsEnd = odsIndex + " << range
             << ".second; odsIndex < odsEnd; ++odsIndex)\n  ";
      else if (variable)
        body << "  for (unsigned odsIndex = " << i
             << "; odsIndex < getInstruction()->" << count
             << "(); ++odsIndex)\n  ";
      body << "  if (!(" << condition << "))\n"
           << (variable ? "      " : "    ") << "return emitOpError(\"" << kind
           << " #";
      if (variable)
        body << "\") << odsIndex << \"";
      else
        body << index;
      body << " must be " << escapeString(value.constraint.getSummary())
           << ", but got \"" << (variable ? "" : ")") << " << " << type
           << ";\n";
    }
  };
  checkTypes(op.getOperands(), "getOperand");
  checkTypes(op.getResults(), "getResult");
  for (const Trait &trait : op.getTraits()) {
    if (auto *pred = dyn_cast<PredTrait>(&trait)) {
      auto condition =
          tgfmtOrFatal(FmtOrigin::at(op.getLoc(), "predicate trait"),
                       pred->getPredTemplate(), ctx);
      body << "  if (!(" << condition << "))\n    return emitOpError(\""
           << escapeString(pred->getSummary()) << "\");\n";
    }
  }
  body << "  return ::llvm::success();";
}

//===----------------------------------------------------------------------===//
// Generator registration
//===----------------------------------------------------------------------===//

static bool emitOpDecls(const RecordKeeper &records, raw_ostream &os) {
  llvm::emitSourceFileHeader("Op Declarations", os, records);
  auto defs = records.getAllDerivedDefinitions("Op");
  // First emit forward declaration for each class, this allows them to refer
  // to each others in traits for example.
  for (const Record *def : defs) {
    Operator op(*def);
    NamespaceEmitter emitter(os, op.getCppNamespace());
    os << "class " << op.getCppClassName() << ";\n";
  }

  // Emit the op class declarations.
  IfDefEmitter scope(os, "GET_OP_CLASSES");
  SmallVector<StringRef> includes{"bir/IR/Builders.h", "bir/IR/OpDefinition.h"};
  std::string decls;
  llvm::raw_string_ostream declOs(decls);
  for (const Record *def : defs) {
    Operator op(*def);
    if (op.hasAssemblyFormat() || bir::tblgen::hasProperties(op) ||
        op.getDef().getValueAsBit("hasCustomAssemblyFormat"))
      includes.push_back("bir/IR/OpImplementation.h");
    if (op.hasAssemblyFormat() && bir::tblgen::hasProperties(op))
      includes.push_back("bir/IR/DialectImplementation.h");
    for (const auto &trait : op.getTraits())
      llvm::append_range(includes, trait.getCppIncludes());
    for (const auto &attr : op.getAttributes())
      llvm::append_range(includes, attr.attr.getCppIncludes());
    for (const auto &operand : op.getOperands())
      llvm::append_range(includes, operand.constraint.getCppIncludes());
    for (const auto &result : op.getResults())
      llvm::append_range(includes, result.constraint.getCppIncludes());

    {
      NamespaceEmitter ns(declOs, op.getCppNamespace());
      OpEmitter(op).emitDecl(declOs, includes);
    }
    if (bir::tblgen::hasProperties(op))
      declOs << "MLIR_DECLARE_EXPLICIT_TYPE_ID(" << op.getCppNamespace()
             << "::detail::" << op.getGenericAdaptorName()
             << "Base::Properties)\n";
    declOs << "MLIR_DECLARE_EXPLICIT_TYPE_ID(" << op.getQualCppClassName()
           << ")\n\n";
  }
  // ODS supplies these headers for the built-in type and trait bases.
  for (StringRef &include : includes) {
    if (include == "mlir/IR/OpDefinition.h")
      include = "bir/IR/OpDefinition.h";
    else if (include == "mlir/IR/Attributes.h")
      include = "bir/IR/Attributes.h";
    else if (include == "mlir/IR/Types.h")
      include = "bir/IR/Types.h";
  }
  bir::tblgen::emitIncludes(os, includes);
  os << decls;
  return false;
}

static bool emitOpDefs(const RecordKeeper &records, raw_ostream &os) {
  llvm::emitSourceFileHeader("Op Definitions", os, records);
  auto defs = records.getAllDerivedDefinitions("Op");
  {
    IfDefEmitter scope(os, "GET_OP_LIST");
    llvm::interleave(
        defs, os,
        [&](const Record *def) { os << Operator(*def).getQualCppClassName(); },
        ",\n");
  }
  IfDefEmitter scope(os, "GET_OP_CLASSES");
  for (const Record *def : defs) {
    Operator op(*def);
    {
      NamespaceEmitter ns(os, op.getCppNamespace());
      OpEmitter(op).emitDef(os);
    }
    if (bir::tblgen::hasProperties(op))
      os << "MLIR_DEFINE_EXPLICIT_TYPE_ID(" << op.getCppNamespace()
         << "::detail::" << op.getGenericAdaptorName() << "Base::Properties)\n";
    os << "MLIR_DEFINE_EXPLICIT_TYPE_ID(" << op.getQualCppClassName()
       << ")\n\n";
  }
  return false;
}

static GenRegistration genOpDecls("gen-op-decls", "Generate op declarations",
                                  emitOpDecls);
static GenRegistration genOpDefs("gen-op-defs", "Generate op definitions",
                                 emitOpDefs);
