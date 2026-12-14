//===- OpDefinitionsGen.cpp - Instruction generator -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "CppGenUtilities.h"
#include "mlir/TableGen/Builder.h"
#include "mlir/TableGen/Class.h"
#include "mlir/TableGen/CodeGenHelpers.h"
#include "mlir/TableGen/Format.h"
#include "mlir/TableGen/GenInfo.h"
#include "mlir/TableGen/Interfaces.h"
#include "mlir/TableGen/Operator.h"
#include "mlir/TableGen/Trait.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/FormatVariadic.h"
#include "llvm/TableGen/CodeGenHelpers.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"

using namespace mlir;
using namespace mlir::tblgen;
using llvm::IfDefEmitter;
using llvm::NamespaceEmitter;
using llvm::PrintFatalError;
using llvm::Record;
using llvm::RecordKeeper;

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

  void emitDecl(raw_ostream &os) const { opClass.writeDeclTo(os); }
  void emitDef(raw_ostream &os) const { opClass.writeDefTo(os); }

private:
  void genTraits();
  void genOpInterfaceMethods(const InterfaceTrait &trait);
  void genNamedAccessors();
  void genBuilder();
  void genDefaultBuilder(bool inferTypes);
  void genCreate(ArrayRef<MethodParameter> params);
  void genVerifier();

  const Operator &op;
  OpClass opClass;
};
} // namespace

OpEmitter::OpEmitter(const Operator &op)
    : op(op), opClass(op.getCppClassName()) {
  if (op.getNumRegions() || op.getNumSuccessors())
    PrintFatalError(op.getLoc(),
                    "instructions cannot have regions or block successors");
  if (op.getNumAttributes() || op.getNumCoreAttributes())
    PrintFatalError(op.getLoc(),
                    "expected operands in the instruction arguments");
  if (op.getNumVariableLengthOperands() || op.getNumVariableLengthResults())
    PrintFatalError(op.getLoc(), "expected fixed-size operands and results");

  genTraits();
  auto *method = opClass.addStaticMethod<Method::Constexpr>(
      "::llvm::StringLiteral", "getOperationName");
  method->body() << "  return ::llvm::StringLiteral(\"" << op.getOperationName()
                 << "\");";
  genNamedAccessors();
  genBuilder();
  genVerifier();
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
// Operands and results
//===----------------------------------------------------------------------===//

void OpEmitter::genNamedAccessors() {
  auto genAccessors = [&](Operator::const_value_range values, bool isOperand) {
    for (auto [i, value] : llvm::enumerate(values)) {
      if (value.name.empty())
        continue;
      std::string getter = op.getGetterName(value.name);
      auto type =
          ("::bir::TypedValue<" + value.constraint.getCppType() + ">").str();
      auto *method = opClass.addMethod(type, getter, Method::ConstInline);
      if (!method)
        PrintFatalError(op.getLoc(), "duplicate getter " + getter);
      method->body() << "  return ::llvm::cast<" << type
                     << ">(getInstruction()->"
                     << (isOperand ? "getOperand" : "getResult") << "(" << i
                     << "));";
      if (isOperand) {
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
}

//===----------------------------------------------------------------------===//
// Builders
//===----------------------------------------------------------------------===//

void OpEmitter::genCreate(ArrayRef<MethodParameter> params) {
  SmallVector<MethodParameter> createParams;
  createParams.emplace_back("::bir::OpBuilder &", "odsBuilder");
  llvm::append_range(createParams, params.drop_front(2));
  auto *method = opClass.addStaticMethod(op.getCppClassName(), "create",
                                         std::move(createParams));
  if (!method)
    PrintFatalError(op.getLoc(), "duplicate create signature");
  auto &body = method->body();
  body << "  ::bir::InstructionState odsState(::bir::InstructionName::get<"
       << op.getCppClassName() << ">(odsBuilder.getContext()));\n"
       << "  build(odsBuilder, odsState";
  for (const auto &param : params.drop_front(2))
    body << ", " << param.getName();
  body << ");\n  return ::llvm::cast<" << op.getCppClassName()
       << ">(odsBuilder.create(odsState));";
}

void OpEmitter::genDefaultBuilder(bool inferTypes) {
  SmallVector<MethodParameter> params;
  params.emplace_back("::bir::OpBuilder &", "odsBuilder");
  params.emplace_back("::bir::InstructionState &", "odsState");

  SmallVector<std::string> types;
  FmtContext ctx;
  ctx.withBuilder("odsBuilder");
  for (auto [index, result] : llvm::enumerate(op.getResults())) {
    if (!inferTypes) {
      auto name = result.name.empty() ? "odsResultType" + std::to_string(index)
                                      : result.name.str();
      params.emplace_back("::bir::Type", name);
      types.push_back(std::move(name));
    } else if (op.getTrait("::bir::OpTrait::SameOperandsAndResultType") &&
               op.getNumOperands()) {
      types.emplace_back("odsState.operands.front().getType()");
    } else if (auto builder = result.constraint.getBuilderCall()) {
      types.push_back(tgfmtOrFatal(
          getConstraintFmtOrigin(result.constraint, op, "type builder"),
          *builder, ctx));
    } else {
      return;
    }
  }

  for (auto [index, operand] : llvm::enumerate(op.getOperands())) {
    auto name = operand.name.empty() ? "odsOperand" + std::to_string(index)
                                     : operand.name.str();
    params.emplace_back("::bir::OpResult", name);
  }
  auto *method = opClass.addStaticMethod("void", "build", params);
  if (!method)
    return;
  auto &body = method->body();
  for (const auto &param :
       ArrayRef<MethodParameter>(params).take_back(op.getNumOperands()))
    body << "  odsState.addOperands(" << param.getName() << ");\n";
  for (const std::string &type : types)
    body << "  odsState.addTypes(" << type << ");\n";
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
  for (auto [i, operand] : llvm::enumerate(op.getOperands()))
    if (!operand.name.empty())
      ctx.addSubst(operand.name,
                   "getInstruction()->getOperand(" + Twine(i) + ")");
  for (auto [i, result] : llvm::enumerate(op.getResults()))
    if (!result.name.empty())
      ctx.addSubst(result.name,
                   "getInstruction()->getResult(" + Twine(i) + ")");

  auto checkTypes = [&](Operator::const_value_range values, StringRef getter) {
    for (auto [i, value] : llvm::enumerate(values)) {
      if (!value.hasPredicate())
        continue;
      ctx.withSelf("getInstruction()->" + getter + "(" + Twine(i) +
                   ").getType()");
      auto condition = tgfmtOrFatal(
          getConstraintFmtOrigin(value.constraint, op, "type predicate"),
          value.constraint.getConditionTemplate(), ctx);
      if (condition != "true")
        body << "  if (!(" << condition
             << "))\n    return ::llvm::failure();\n";
    }
  };
  checkTypes(op.getOperands(), "getOperand");
  checkTypes(op.getResults(), "getResult");
  for (const Trait &trait : op.getTraits()) {
    if (auto *pred = dyn_cast<PredTrait>(&trait)) {
      auto condition =
          tgfmtOrFatal(FmtOrigin::at(op.getLoc(), "predicate trait"),
                       pred->getPredTemplate(), ctx);
      body << "  if (!(" << condition << "))\n    return ::llvm::failure();\n";
    }
  }
  body << "  return ::llvm::success();";
}

//===----------------------------------------------------------------------===//
// Generator registration
//===----------------------------------------------------------------------===//

static bool emitOpDecls(const RecordKeeper &records, raw_ostream &os) {
  llvm::emitSourceFileHeader("Op Declarations", os, records);
  auto defs = records.getAllDerivedDefinitions("BIR_Op");
  IfDefEmitter scope(os, "GET_OP_CLASSES");
  SmallVector<StringRef> includes{"bir/IR/Builders.h", "bir/IR/OpDefinition.h"};
  std::string decls;
  llvm::raw_string_ostream declOs(decls);
  for (const Record *def : defs) {
    Operator op(*def);
    for (const auto &trait : op.getTraits())
      llvm::append_range(includes, trait.getCppIncludes());
    for (const auto &operand : op.getOperands())
      llvm::append_range(includes, operand.constraint.getCppIncludes());
    for (const auto &result : op.getResults())
      llvm::append_range(includes, result.constraint.getCppIncludes());

    {
      NamespaceEmitter ns(declOs, op.getCppNamespace());
      bir::tblgen::emitSummaryAndDescComments(declOs, op.getSummary(),
                                              op.getDescription());
      OpEmitter(op).emitDecl(declOs);
    }
    declOs << "MLIR_DECLARE_EXPLICIT_TYPE_ID(" << op.getQualCppClassName()
           << ")\n\n";
  }
  // ODS supplies these headers for the built-in type and trait bases.
  for (StringRef &include : includes) {
    if (include == "mlir/IR/OpDefinition.h")
      include = "bir/IR/OpDefinition.h";
    else if (include == "mlir/IR/Types.h")
      include = "bir/IR/Types.h";
  }
  bir::tblgen::emitIncludes(os, includes);
  os << decls;
  return false;
}

static bool emitOpDefs(const RecordKeeper &records, raw_ostream &os) {
  llvm::emitSourceFileHeader("Op Definitions", os, records);
  auto defs = records.getAllDerivedDefinitions("BIR_Op");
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
    os << "MLIR_DEFINE_EXPLICIT_TYPE_ID(" << op.getQualCppClassName()
       << ")\n\n";
  }
  return false;
}

static GenRegistration genOpDecls("gen-op-decls", "Generate op declarations",
                                  emitOpDecls);
static GenRegistration genOpDefs("gen-op-defs", "Generate op definitions",
                                 emitOpDefs);
