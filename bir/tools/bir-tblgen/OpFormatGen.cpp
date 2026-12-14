//===- OpFormatGen.cpp - Operation assembly format generator --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "OpFormatGen.h"
#include "FormatGen.h"
#include "mlir/TableGen/Class.h"
#include "mlir/TableGen/CodeGenHelpers.h"
#include "mlir/TableGen/Operator.h"
#include "mlir/TableGen/Trait.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Signals.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/TableGen/Error.h"

using namespace mlir;
using namespace mlir::tblgen;

namespace {
/// This class represents an instance of an op variable element. A variable
/// refers to something registered on the operation itself, e.g. an operand,
/// result, attribute, region, or successor.
template <typename VarT, VariableElement::Kind VariableKind>
class OpVariableElement : public VariableElementBase<VariableKind> {
public:
  using Base = OpVariableElement<VarT, VariableKind>;

  /// Create an op variable element with the variable value.
  OpVariableElement(const VarT *var) : var(var) {}

  /// Get the variable.
  const VarT *getVar() const { return var; }

protected:
  /// The op variable, e.g. a type or attribute constraint.
  const VarT *var;
};

/// This class represents a variable that refers to an operand argument.
using OperandVariable =
    OpVariableElement<NamedTypeConstraint, VariableElement::Operand>;

/// This class represents a variable that refers to a result.
using ResultVariable =
    OpVariableElement<NamedTypeConstraint, VariableElement::Result>;

/// This class represents a variable that refers to a region.
using RegionVariable = OpVariableElement<NamedRegion, VariableElement::Region>;

/// This class represents the `operands` directive. This directive represents
/// all of the operands of an operation.
using OperandsDirective = DirectiveElementBase<DirectiveElement::Operands>;

/// This class represents the `attr-dict` directive. This directive represents
/// the attribute dictionary of the operation.
class AttrDictDirective
    : public DirectiveElementBase<DirectiveElement::AttrDict> {
public:
  explicit AttrDictDirective(bool withKeyword) : withKeyword(withKeyword) {}

  /// Return whether the dictionary should be printed with the 'attributes'
  /// keyword.
  bool isWithKeyword() const { return withKeyword; }

private:
  /// If the dictionary should be printed with the 'attributes' keyword.
  bool withKeyword;
};

/// This class represents the `type` directive.
class TypeDirective : public DirectiveElementBase<DirectiveElement::Type> {
public:
  TypeDirective(FormatElement *arg) : arg(arg) {}

  FormatElement *getArg() const { return arg; }

  /// Indicate if this type is printed "qualified" (that is it is
  /// prefixed with the `!dialect.mnemonic`).
  bool shouldBeQualified() { return shouldBeQualifiedFlag; }
  void setShouldBeQualified(bool qualified = true) {
    shouldBeQualifiedFlag = qualified;
  }

private:
  /// The argument that is used to format the directive.
  FormatElement *arg;

  bool shouldBeQualifiedFlag = false;
};

struct OperationFormat {
  void genParser(const Operator &op, Class &opClass);
  void genElementParser(FormatElement *element, MethodBody &body,
                        const Operator &op);
  void genPrinter(const Operator &op, Class &opClass);
  void genElementPrinter(FormatElement *element, MethodBody &body,
                         const Operator &op, bool &shouldEmitSpace,
                         bool &lastWasPunctuation);

  std::vector<FormatElement *> elements;
  bool allOperands = false;
  const NamedTypeConstraint *optionalOperand = nullptr;
  llvm::SmallPtrSet<const NamedTypeConstraint *, 4> seenResultTypes;
};
} // namespace

//===----------------------------------------------------------------------===//
// OpFormatParser
//===----------------------------------------------------------------------===//

/// Function to find an element within the given range that has the same name as
/// 'name'.
template <typename RangeT>
static auto findArg(RangeT &&range, StringRef name) {
  auto it = llvm::find_if(range, [=](auto &arg) { return arg.name == name; });
  return it != range.end() ? &*it : nullptr;
}

namespace {
/// This class implements a parser for an instance of an operation assembly
/// format.
class OpFormatParser : public FormatParser {
public:
  OpFormatParser(llvm::SourceMgr &mgr, OperationFormat &format,
                 const Operator &op)
      : FormatParser(mgr, op.getLoc()[0]), fmt(format), op(op) {}

protected:
  /// Verify the format elements.
  LogicalResult verify(SMLoc loc, ArrayRef<FormatElement *> elements) override;
  /// Verify the arguments to a custom directive.
  LogicalResult
  verifyCustomDirectiveArguments(SMLoc loc,
                                 ArrayRef<FormatElement *> arguments) override;
  /// Verify the elements of an optional group.
  LogicalResult verifyOptionalGroupElements(SMLoc loc,
                                            ArrayRef<FormatElement *> elements,
                                            FormatElement *anchor) override;

  LogicalResult markQualified(SMLoc loc, FormatElement *element) override;

  /// Parse an operation variable.
  FailureOr<FormatElement *> parseVariableImpl(SMLoc loc, StringRef name,
                                               Context ctx) override;
  /// Parse an operation format directive.
  FailureOr<FormatElement *>
  parseDirectiveImpl(SMLoc loc, FormatToken::Kind kind, Context ctx) override;

private:
  FailureOr<FormatElement *> parseAttrDictDirective(SMLoc loc, Context ctx,
                                                    bool withKeyword);
  FailureOr<FormatElement *> parseOperandsDirective(SMLoc loc, Context ctx);
  FailureOr<FormatElement *> parseTypeDirective(SMLoc loc, Context ctx);
  FailureOr<FormatElement *> parseTypeDirectiveOperand(SMLoc loc,
                                                       bool isRefChild);

  OperationFormat &fmt;
  const Operator &op;
  bool hasAttrDict = false;
  llvm::SmallPtrSet<const NamedTypeConstraint *, 4> seenOperands;
  llvm::SmallPtrSet<const NamedRegion *, 2> seenRegions;
};
} // namespace

LogicalResult OpFormatParser::verify(SMLoc loc,
                                     ArrayRef<FormatElement *> elements) {
  // Check that the attribute dictionary is in the format.
  if (!hasAttrDict)
    return emitError(loc, "'attr-dict' directive not found in "
                          "custom assembly format");

  for (const auto &operand : op.getOperands()) {
    if (!fmt.allOperands && !seenOperands.contains(&operand))
      return emitError(loc, "operand '" + operand.name +
                                "' not found in custom assembly format");
    if (!fmt.allOperands && operand.isVariableLength() &&
        fmt.optionalOperand != &operand)
      return emitError(
          loc, "expected an optional group for variable length operand '" +
                   operand.name + "'");
  }
  for (const auto &region : op.getRegions())
    if (!seenRegions.contains(&region))
      return emitError(loc, "region '" + region.name +
                                "' not found in custom assembly format");
  if (op.getNumVariableLengthResults())
    return emitError(loc, "expected a fixed number of results");

  for (const auto &result : op.getResults()) {
    if (fmt.seenResultTypes.contains(&result) ||
        result.constraint.getBuilderCall())
      continue;
    if (op.getTrait("::bir::OpTrait::SameOperandsAndResultType") &&
        op.getNumOperands() && !op.getOperand(0).isVariableLength())
      continue;
    return emitError(
        loc, "type of result '" + result.name +
                 "' is not buildable and a buildable type cannot be inferred");
  }
  for (auto *element : elements)
    if (!isa<LiteralElement, WhitespaceElement, OperandVariable, RegionVariable,
             AttrDictDirective, TypeDirective, OperandsDirective,
             OptionalElement>(element))
      return emitError(loc, "unsupported format element");
  return success();
}

LogicalResult OpFormatParser::verifyCustomDirectiveArguments(
    SMLoc loc, ArrayRef<FormatElement *> arguments) {
  return emitError(loc, "unsupported custom directive");
}

LogicalResult OpFormatParser::verifyOptionalGroupElements(
    SMLoc loc, ArrayRef<FormatElement *> elements, FormatElement *anchor) {
  if (elements.empty())
    return success();
  if (anchor && !isa<OperandVariable>(anchor))
    return emitError(
        loc, "expected a variable length operand to anchor the optional group");
  for (auto *element : elements) {
    if (isa<LiteralElement, WhitespaceElement>(element))
      continue;
    auto *operand = dyn_cast<OperandVariable>(element);
    if (!operand || operand != anchor || !operand->getVar()->isVariableLength())
      return emitError(
          loc,
          "only variable length operands can be used within an optional group");
    fmt.optionalOperand = operand->getVar();
  }
  return success();
}

LogicalResult OpFormatParser::markQualified(SMLoc loc, FormatElement *element) {
  if (auto *type = dyn_cast<TypeDirective>(element)) {
    type->setShouldBeQualified();
    return success();
  }
  return emitError(loc, "expected 'type' directive");
}

FailureOr<FormatElement *>
OpFormatParser::parseVariableImpl(SMLoc loc, StringRef name, Context ctx) {
  // Check that the parsed argument is something actually registered on the op.

  // Operands
  if (const NamedTypeConstraint *operand = findArg(op.getOperands(), name)) {
    if (ctx == TopLevelContext || ctx == CustomDirectiveContext) {
      if (fmt.allOperands || !seenOperands.insert(operand).second)
        return emitError(loc, "operand '" + name + "' is already bound");
    } else if (ctx == RefDirectiveContext && !seenOperands.count(operand)) {
      return emitError(loc, "operand '" + name +
                                "' must be bound before it is referenced");
    }
    return create<OperandVariable>(operand);
  }
  // Regions
  if (const NamedRegion *region = findArg(op.getRegions(), name)) {
    if (ctx == TopLevelContext || ctx == CustomDirectiveContext) {
      if (!seenRegions.insert(region).second)
        return emitError(loc, "region '" + name + "' is already bound");
    } else if (ctx == RefDirectiveContext) {
      if (!seenRegions.count(region))
        return emitError(loc, "region '" + name +
                                  "' must be bound before it is referenced");
    } else {
      return emitError(loc, "regions can only be used at the top level "
                            "or in a ref directive");
    }
    return create<RegionVariable>(region);
  }
  // Results.
  if (const auto *result = findArg(op.getResults(), name)) {
    if (ctx != TypeDirectiveContext)
      return emitError(loc, "result variables can only be used as a child "
                            "to a 'type' directive");
    return create<ResultVariable>(result);
  }

  return emitError(
      loc, "expected variable to refer to an operand, region, or result");
}

FailureOr<FormatElement *>
OpFormatParser::parseDirectiveImpl(SMLoc loc, FormatToken::Kind kind,
                                   Context ctx) {
  switch (kind) {

  case FormatToken::kw_attr_dict:
    return parseAttrDictDirective(loc, ctx,
                                  /*withKeyword=*/false);
  case FormatToken::kw_attr_dict_w_keyword:
    return parseAttrDictDirective(loc, ctx,
                                  /*withKeyword=*/true);

  case FormatToken::kw_operands:
    return parseOperandsDirective(loc, ctx);

  case FormatToken::kw_type:
    return parseTypeDirective(loc, ctx);

  default:
    return emitError(loc, "unsupported directive kind");
  }
}

FailureOr<FormatElement *>
OpFormatParser::parseAttrDictDirective(SMLoc loc, Context context,
                                       bool withKeyword) {
  if (context == TypeDirectiveContext)
    return emitError(loc, "'attr-dict' directive can only be used as a "
                          "top-level directive");

  if (context == RefDirectiveContext) {
    if (!hasAttrDict)
      return emitError(loc, "'ref' of 'attr-dict' is not bound by a prior "
                            "'attr-dict' directive");

    // Otherwise, this is a top-level context.
  } else {
    if (hasAttrDict)
      return emitError(loc, "'attr-dict' directive has already been seen");
    hasAttrDict = true;
  }

  return create<AttrDictDirective>(withKeyword);
}

FailureOr<FormatElement *>
OpFormatParser::parseOperandsDirective(SMLoc loc, Context context) {
  if (context == RefDirectiveContext) {
    if (!fmt.allOperands)
      return emitError(loc, "'ref' of 'operands' is not bound by a prior "
                            "'operands' directive");

  } else if (context == TopLevelContext || context == CustomDirectiveContext) {
    if (fmt.allOperands || !seenOperands.empty())
      return emitError(loc, "'operands' directive creates overlap in format");
    fmt.allOperands = true;
  }
  return create<OperandsDirective>();
}

FailureOr<FormatElement *> OpFormatParser::parseTypeDirective(SMLoc loc,
                                                              Context context) {
  if (context == TypeDirectiveContext)
    return emitError(loc, "'type' cannot be used as a child of another `type`");

  bool isRefChild = context == RefDirectiveContext;
  FailureOr<FormatElement *> operand;
  if (failed(parseToken(FormatToken::l_paren,
                        "expected '(' before argument list")) ||
      failed(operand = parseTypeDirectiveOperand(loc, isRefChild)) ||
      failed(
          parseToken(FormatToken::r_paren, "expected ')' after argument list")))
    return failure();

  return create<TypeDirective>(*operand);
}

FailureOr<FormatElement *>
OpFormatParser::parseTypeDirectiveOperand(SMLoc loc, bool isRefChild) {
  FailureOr<FormatElement *> result = parseElement(TypeDirectiveContext);
  if (failed(result))
    return failure();

  auto *var = dyn_cast<ResultVariable>(*result);
  if (!var)
    return emitError(loc, "expected a result variable in 'type' directive");
  if (!fmt.seenResultTypes.insert(var->getVar()).second)
    return emitError(loc, "'type' of '" + var->getVar()->name +
                              "' is already bound");
  return *result;
}

/// Generate the parser for a literal value.
static void genLiteralParser(StringRef value, MethodBody &body) {
  // Handle the case of a keyword/identifier.
  if (value.front() == '_' || isalpha(value.front())) {
    body << "Keyword(\"" << value << "\")";
    return;
  }
  body << (StringRef)StringSwitch<StringRef>(value)
              .Case("->", "Arrow()")
              .Case(":", "Colon()")
              .Case(",", "Comma()")
              .Case("=", "Equal()")
              .Case("<", "Less()")
              .Case(">", "Greater()")
              .Case("{", "LBrace()")
              .Case("}", "RBrace()")
              .Case("(", "LParen()")
              .Case(")", "RParen()")
              .Case("[", "LSquare()")
              .Case("]", "RSquare()")
              .Case("?", "Question()")
              .Case("+", "Plus()")
              .Case("-", "Minus()")
              .Case("*", "Star()")
              .Case("...", "Ellipsis()");
}

void OperationFormat::genElementParser(FormatElement *element, MethodBody &body,
                                       const Operator &op) {
  if (auto *optional = dyn_cast<OptionalElement>(element)) {
    ArrayRef<FormatElement *> thenElements =
        optional->getThenElements(/*parseable=*/true);

    // Generate a special optional parser for the first element to gate the
    // parsing of the rest of the elements.
    FormatElement *firstElement = thenElements.front();

    if (auto *literal = dyn_cast<LiteralElement>(firstElement)) {
      body << "  if (::llvm::succeeded(parser.parseOptional";
      genLiteralParser(literal->getSpelling(), body);
      body << ")) {\n";

      thenElements = thenElements.drop_front();
    } else {
      body << "  if (!parser.isEndOfStatement()) {\n";
    }

    body.indent();
    for (auto *child : thenElements)
      genElementParser(child, body, op);
    auto elseElements = optional->getElseElements();
    if (!elseElements.empty()) {
      body.unindent() << "  } else {\n";
      body.indent();
      for (auto *child : elseElements)
        genElementParser(child, body, op);
    }
    body.unindent() << "  }\n";
    return;
  }

  if (isa<WhitespaceElement>(element))
    return;

  if (auto *attrDict = dyn_cast<AttrDictDirective>(element)) {
    if (attrDict->isWithKeyword())
      body << "  if "
              "(::llvm::succeeded(parser.parseOptionalKeyword(\"attributes\")"
              ") &&\n"
           << "      parser.parseOptionalAttrDict(result.attributes))\n";
    else
      body << "  if (parser.parseOptionalAttrDict(result.attributes))\n";
    body << "    return ::llvm::failure();\n";
    return;
  }

  body << "  if (parser.parse";
  if (auto *literal = dyn_cast<LiteralElement>(element)) {
    genLiteralParser(literal->getSpelling(), body);
  } else if (auto *operand = dyn_cast<OperandVariable>(element)) {
    if (operand->getVar()->isOptional())
      body << "Operand(result.operands.emplace_back())";
    else if (operand->getVar()->isVariadic())
      body << "OperandList(result.operands)";
    else
      body << "Operand(result.operands["
           << operand->getVar() - op.operand_begin() << "])";
  } else if (auto *region = dyn_cast<RegionVariable>(element)) {
    body << "Region(*result.regions[" << region->getVar() - op.region_begin()
         << "])";
  } else if (isa<OperandsDirective>(element)) {
    body << "OperandList(result.operands)";
  } else {
    auto *type = cast<TypeDirective>(element);
    auto *result = cast<ResultVariable>(type->getArg());
    body << "Type(result.types[" << result->getVar() - op.result_begin()
         << "])";
  }
  body << ")\n    return ::llvm::failure();\n";
}

void OperationFormat::genParser(const Operator &op, Class &opClass) {
  SmallVector<MethodParameter> paramList;
  paramList.emplace_back("::bir::OpAsmParser &", "parser");
  paramList.emplace_back("::bir::InstructionState &", "result");

  auto *method = opClass.addStaticMethod("::bir::ParseResult", "parse",
                                         std::move(paramList));
  auto &body = method->body();

  // BIR operands are nested expressions. Parsing them resolves their types
  // immediately, even when the assembly order differs from the operand order.
  unsigned numFixedOperands =
      op.getNumOperands() - op.getNumVariableLengthOperands();
  if (!allOperands && numFixedOperands)
    body << "  result.operands.resize(" << numFixedOperands << ");\n";
  if (op.getNumResults())
    body << "  result.types.resize(" << op.getNumResults() << ");\n";
  for (unsigned i = 0; i < op.getNumRegions(); ++i)
    body << "  result.addRegion();\n";

  for (FormatElement *element : elements)
    genElementParser(element, body, op);

  FmtContext ctx;
  ctx.withBuilder("parser.getBuilder()");
  for (auto [index, result] : llvm::enumerate(op.getResults())) {
    if (seenResultTypes.contains(&result))
      continue;
    body << "  result.types[" << index << "] = ";
    if (auto builder = result.constraint.getBuilderCall()) {
      body << tgfmtOrFatal(
          getConstraintFmtOrigin(result.constraint, op, "type builder"),
          *builder, ctx);
    } else {
      if (allOperands)
        body << "result.operands.empty() ? ::bir::Type() : ";
      body << "result.operands.front().getType()";
    }
    body << ";\n";
  }
  body << "  return ::llvm::success();";
}

/// Generate the printer for a literal value. `shouldEmitSpace` is true if a
/// space should be emitted before this element. `lastWasPunctuation` is true if
/// the previous element was a punctuation literal.
static void genLiteralPrinter(StringRef value, MethodBody &body,
                              bool &shouldEmitSpace, bool &lastWasPunctuation) {
  body << "  _odsPrinter << \"";

  // Don't insert a space for certain punctuation.
  if (shouldEmitSpace && shouldEmitSpaceBefore(value, lastWasPunctuation))
    body << ' ';
  body << value << "\";\n";

  // Insert a space after certain literals.
  shouldEmitSpace =
      value.size() != 1 || !StringRef("<({[").contains(value.front());
  lastWasPunctuation = value.front() != '_' && !isalpha(value.front());
}

/// Generate the printer for a space. `shouldEmitSpace` and `lastWasPunctuation`
/// are set to false.
static void genSpacePrinter(bool value, MethodBody &body, bool &shouldEmitSpace,
                            bool &lastWasPunctuation) {
  if (value) {
    body << "  _odsPrinter << ' ';\n";
    lastWasPunctuation = false;
  } else {
    lastWasPunctuation = true;
  }
  shouldEmitSpace = false;
}

static void genOptionalGroupPrinterAnchor(FormatElement *anchor,
                                          const Operator &op,
                                          MethodBody &body) {
  auto *element = cast<OperandVariable>(anchor);
  const NamedTypeConstraint *var = element->getVar();
  std::string name = op.getGetterName(var->name);
  if (var->isOptional())
    body << name << "()";
  else if (var->isVariadic())
    body << "!" << name << "().empty()";
}

void OperationFormat::genElementPrinter(FormatElement *element,
                                        MethodBody &body, const Operator &op,
                                        bool &shouldEmitSpace,
                                        bool &lastWasPunctuation) {
  if (LiteralElement *literal = dyn_cast<LiteralElement>(element))
    return genLiteralPrinter(literal->getSpelling(), body, shouldEmitSpace,
                             lastWasPunctuation);

  // Emit a whitespace element.
  if (auto *space = dyn_cast<WhitespaceElement>(element)) {
    if (space->getValue() == "\\n") {
      body << "  _odsPrinter.printNewline();\n";
    } else {
      genSpacePrinter(!space->getValue().empty(), body, shouldEmitSpace,
                      lastWasPunctuation);
    }
    return;
  }

  // Emit an optional group.
  if (OptionalElement *optional = dyn_cast<OptionalElement>(element)) {
    // Emit the check for the presence of the anchor element.
    FormatElement *anchor = optional->getAnchor();
    body << "  if (";
    if (optional->isInverted())
      body << "!";
    genOptionalGroupPrinterAnchor(anchor, op, body);
    body << ") {\n";
    body.indent();
    ArrayRef<FormatElement *> thenElements = optional->getThenElements();
    ArrayRef<FormatElement *> elseElements = optional->getElseElements();
    auto genElementPrinters = [&](ArrayRef<FormatElement *> elements) {
      for (auto *childElement : elements)
        genElementPrinter(childElement, body, op, shouldEmitSpace,
                          lastWasPunctuation);
    };

    // Emit each of the elements.
    genElementPrinters(thenElements);
    body << "}";

    // Emit each of the else elements.
    if (!elseElements.empty()) {
      body << " else {\n";
      genElementPrinters(elseElements);
      body << "}";
    }

    body.unindent() << "\n";
    return;
  }

  if (auto *attrDict = dyn_cast<AttrDictDirective>(element)) {
    if (attrDict->isWithKeyword())
      body << "  if (!getInstruction()->getAttrs().empty())\n"
              "    _odsPrinter << \" attributes\";\n";
    body
        << "  "
           "_odsPrinter.printOptionalAttrDict(getInstruction()->getAttrs());\n";
    lastWasPunctuation = false;
    return;
  }

  // Optionally insert a space before the next element. The AttrDict printer
  // already adds a space as necessary.
  if (shouldEmitSpace || !lastWasPunctuation)
    body << "  _odsPrinter << ' ';\n";
  lastWasPunctuation = false;
  shouldEmitSpace = true;

  if (auto *operand = dyn_cast<OperandVariable>(element)) {
    body << "  _odsPrinter << " << op.getGetterName(operand->getVar()->name)
         << "();\n";
  } else if (auto *region = dyn_cast<RegionVariable>(element)) {
    body << "  _odsPrinter.printRegion("
         << op.getGetterName(region->getVar()->name) << "());\n";
  } else if (isa<OperandsDirective>(element)) {
    body << "  _odsPrinter << getInstruction()->getOperands();\n";
  } else {
    auto *type = cast<TypeDirective>(element);
    auto *result = cast<ResultVariable>(type->getArg());
    body << "  _odsPrinter << getInstruction()->getResultType("
         << result->getVar() - op.result_begin() << ");\n";
  }
}

void OperationFormat::genPrinter(const Operator &op, Class &opClass) {
  // Printing is not performance sensitive. LLVM_ATTRIBUTE_MINSIZE reduces
  // binary size and compiler work for printers generated for every operation.
  auto *method = opClass.addMethod(
      "LLVM_ATTRIBUTE_MINSIZE void", "print",
      MethodParameter("::bir::OpAsmPrinter &", "_odsPrinter"));
  auto &body = method->body();

  body << "  _odsPrinter.printOpName(getInstruction());\n";
  // Flags for if we should emit a space, and if the last element was
  // punctuation.
  bool shouldEmitSpace = true, lastWasPunctuation = false;
  for (FormatElement *element : elements)
    genElementPrinter(element, body, op, shouldEmitSpace, lastWasPunctuation);
}

void bir::tblgen::generateOpFormat(const Operator &op, Class &opClass) {
  // Parse the format description.
  llvm::SourceMgr mgr;
  mgr.AddNewSourceBuffer(
      llvm::MemoryBuffer::getMemBuffer(op.getAssemblyFormat()), SMLoc());
  OperationFormat format;
  OpFormatParser parser(mgr, format, op);
  FailureOr<std::vector<FormatElement *>> elements = parser.parse();
  if (failed(elements)) {
    // Exit the process if format errors are treated as fatal.
    if (formatErrorIsFatal) {
      // Invoke the interrupt handlers to run the file cleanup handlers.
      llvm::sys::RunInterruptHandlers();
      std::exit(1);
    }
    return;
  }
  format.elements = std::move(*elements);

  // Generate the printer and parser based on the parsed format.
  format.genParser(op, opClass);
  format.genPrinter(op, opClass);
}
