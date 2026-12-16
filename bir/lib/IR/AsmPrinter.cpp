//===- AsmPrinter.cpp - Assembly printer ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/AsmState.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Instruction.h"
#include "bir/IR/Location.h"
#include "bir/IR/OpImplementation.h"
#include "bir/IR/Verifier.h"
#include "bir/Interfaces/FlagInterfaces.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Endian.h"
#include "llvm/Support/SaveAndRestore.h"

#include "bir/IR/OpAsmInterface.cpp.inc"

using namespace bir;
using llvm::SmallString;

/// This is out-of-line to work-around
/// https://github.com/llvm/llvm-project/issues/62918
ParseResult AsmParser::parseTypeList(llvm::SmallVectorImpl<Type> &result) {
  return parseCommaSeparatedList(
      [&]() { return parseType(result.emplace_back()); });
}

namespace bir::detail {
template <typename Range>
static void printDimensionList(raw_ostream &stream, Range &&shape) {
  llvm::interleave(
      shape, stream,
      [&stream](const auto &dimSize) {
        if (dimSize == VectorType::kDynamic)
          stream << "?";
        else
          stream << dimSize;
      },
      "x");
}
} // namespace bir::detail

void AsmPrinter::printDimensionList(ArrayRef<int64_t> shape) {
  detail::printDimensionList(getStream(), shape);
}

class AsmPrinter::Impl {
public:
  explicit Impl(raw_ostream &os) : os(os) {}
  AsmState *state = nullptr;

  raw_ostream &getStream() { return os; }
  void printNewline() {
    os << '\n';
    os.indent(currentIndent);
  }
  void increaseIndent() { currentIndent += indentWidth; }
  void decreaseIndent() {
    assert(currentIndent >= indentWidth && "invalid indentation");
    currentIndent -= indentWidth;
  }

  void printType(Type type);
  void printAttribute(Attribute attr, bool elideType = false);
  void printEscapedString(StringRef str);

protected:
  raw_ostream &os;
  unsigned currentIndent = 0;
  static constexpr unsigned indentWidth = 2;
};

static bool isBareIdentifier(StringRef name) {
  if (name.empty() || (!llvm::isAlpha(name[0]) && name[0] != '_'))
    return false;
  return llvm::all_of(name.drop_front(), [](char c) {
    return llvm::isAlnum(c) || c == '_' || c == '$' || c == '.';
  });
}

void AsmPrinter::Impl::printEscapedString(StringRef str) {
  os << '"';
  llvm::printEscapedString(str, os);
  os << '"';
}

void AsmPrinter::Impl::printType(Type type) {
  if (!type) {
    os << "<<NULL TYPE>>";
  } else if (auto intType = dyn_cast<IntegerType>(type)) {
    os << 'i' << intType.getWidth();
  } else if (isa<NoneType>(type)) {
    os << "none";
  } else if (auto print = type.getAbstractType().getPrintAssemblyFn()) {
    AsmPrinter printer(*this);
    print(type, printer);
  } else {
    os << "<<UNKNOWN TYPE>>";
  }
}

void AsmPrinter::Impl::printAttribute(Attribute attr, bool elideType) {
  Type type;
  if (!attr) {
    os << "<<NULL ATTRIBUTE>>";
    return;
  }
  if (auto typeAttr = dyn_cast<TypeAttr>(attr)) {
    printType(typeAttr.getValue());
    return;
  }
  if (auto array = dyn_cast<ArrayAttr>(attr)) {
    os << '[';
    llvm::interleaveComma(array, os,
                          [&](Attribute element) { printAttribute(element); });
    os << ']';
    return;
  }
  if (auto symbol = dyn_cast<SymbolRefAttr>(attr)) {
    AsmPrinter printer(*this);
    printer.printSymbolName(symbol.getRootReference());
    for (FlatSymbolRefAttr ref : symbol.getNestedReferences()) {
      os << "::";
      printer.printSymbolName(ref.getValue());
    }
    return;
  }
  if (isa<UnitAttr>(attr)) {
    os << "unit";
    return;
  }
  if (auto array = dyn_cast<DenseI32ArrayAttr>(attr)) {
    os << "array<i32";
    if (!array.asArrayRef().empty()) {
      os << ": ";
      llvm::interleaveComma(array.asArrayRef(), os);
    }
    os << '>';
    return;
  }

  if (auto array = dyn_cast<DenseI64ArrayAttr>(attr)) {
    os << "array<i64";
    if (!array.asArrayRef().empty()) {
      os << ": ";
      llvm::interleaveComma(array.asArrayRef(), os);
    }
    os << '>';
    return;
  }
  if (auto dict = dyn_cast<DictionaryAttr>(attr)) {
    os << '{';
    llvm::interleaveComma(dict, os, [&](NamedAttribute named) {
      StringRef name = named.getName().getValue();
      if (isBareIdentifier(name))
        os << name;
      else
        printEscapedString(name);
      if (!isa<UnitAttr>(named.getValue())) {
        os << " = ";
        printAttribute(named.getValue());
      }
    });
    os << '}';
    return;
  }
  if (isa<UnknownLoc>(attr)) {
    os << "loc(unknown)";
    return;
  }
  if (auto range = dyn_cast<ByteRangeLoc>(attr)) {
    os << "loc(bytes<";
    if (Attribute view = range.getView()) {
      printAttribute(view);
      os << ", ";
    }
    os << "0x" << llvm::utohexstr(range.getOffset()) << ", "
       << range.getLength() << ">)";
    return;
  }
  if (auto intAttr = dyn_cast<IntegerAttr>(attr)) {
    type = intAttr.getType();
    const APInt &bits = intAttr.getValue();
    bits.print(os, /*isSigned=*/bits.getBitWidth() > 1);
  } else if (auto floatAttr = dyn_cast<FloatAttr>(attr)) {
    type = floatAttr.getType();
    const APFloat &value = floatAttr.getValue();
    if (!value.isFinite()) {
      AsmPrinter(*this).printFloat(value);
    } else {
      llvm::SmallString<32> text;
      value.toString(text);
      os << text;
      if (text.str().find_first_of(".eE") == StringRef::npos)
        os << ".0";
    }
  } else if (auto strAttr = dyn_cast<StringAttr>(attr)) {
    printEscapedString(strAttr.getValue());
    type = strAttr.getType();
  } else if (auto print = attr.getAbstractAttribute().getPrintAssemblyFn()) {
    AsmPrinter printer(*this);
    print(attr, printer);
    return;
  } else {
    os << "<<UNKNOWN ATTRIBUTE>>";
    return;
  }
  if (!elideType && !isa<NoneType>(type)) {
    os << " : ";
    printType(type);
  }
}

void bir::detail::printDialectSymbol(AsmPrinter &printer, char prefix,
                                     StringRef name) {
  printer << prefix << name;
}

AsmPrinter::~AsmPrinter() = default;
raw_ostream &AsmPrinter::getStream() const { return impl->getStream(); }
void AsmPrinter::printNewline() { impl->printNewline(); }
void AsmPrinter::increaseIndent() { impl->increaseIndent(); }
void AsmPrinter::decreaseIndent() { impl->decreaseIndent(); }
/// Print a floating point value in a way that the parser will be able to
/// round-trip losslessly.
static void printFloatValue(const APFloat &apValue, raw_ostream &os,
                            bool *printedHex = nullptr) {
  // We would like to output the FP constant value in exponential notation,
  // but we cannot do this if doing so will lose precision.  Check here to
  // make sure that we only output it in exponential format if we can parse
  // the value back and get the same value.
  bool isInf = apValue.isInfinity();
  bool isNaN = apValue.isNaN();
  if (!isInf && !isNaN) {
    SmallString<128> strValue;
    bool isLossless = apValue.toStringRoundTrip(strValue,
                                                /*FormatPrecision=*/6,
                                                /*FormatMaxPadding=*/0,
                                                /*TruncateZero=*/false);

    // Check to make sure that the stringized number is not some string like
    // "Inf" or NaN, that atof will accept, but the lexer will not.  Check
    // that the string matches the "[-+]?[0-9]" regex.
    assert(((strValue[0] >= '0' && strValue[0] <= '9') ||
            ((strValue[0] == '-' || strValue[0] == '+') &&
             (strValue[1] >= '0' && strValue[1] <= '9'))) &&
           "[-+]?[0-9] regex does not match!");

    // Lossless if it parses back to the same value.
    if (isLossless) {
      os << strValue;
      return;
    }

    // If it is not, use the default format of APFloat instead of the
    // exponential notation.
    strValue.clear();
    apValue.toString(strValue);

    // Make sure that we can parse the default form as a float.
    if (strValue.str().contains('.')) {
      os << strValue;
      return;
    }
  }

  // Print special values in hexadecimal format. The sign bit should be included
  // in the literal.
  if (printedHex)
    *printedHex = true;
  SmallVector<char, 16> str;
  APInt apInt = apValue.bitcastToAPInt();
  apInt.toString(str, /*Radix=*/16, /*Signed=*/false,
                 /*formatAsCLiteral=*/true);
  os << str;
}

void AsmPrinter::printFloat(const APFloat &value) {
  printFloatValue(value, getStream());
}

void AsmPrinter::printResourceHandle(const AsmDialectResourceHandle &resource) {
  auto *interface = resource.getDialect();
  printKeywordOrString(interface->getResourceKey(resource));
  if (impl->state)
    impl->state->getDialectResources()[interface].insert(resource);
}

void AsmPrinter::printType(Type type) { impl->printType(type); }
void AsmPrinter::printAttribute(Attribute attr) { impl->printAttribute(attr); }
void AsmPrinter::printAttributeWithoutType(Attribute attr) {
  impl->printAttribute(attr, /*elideType=*/true);
}
void AsmPrinter::printString(StringRef str) { impl->printEscapedString(str); }
void AsmPrinter::printKeywordOrString(StringRef keyword) {
  if (isBareIdentifier(keyword))
    getStream() << keyword;
  else
    printString(keyword);
}

void AsmPrinter::printSymbolName(StringRef symbolRef) {
  auto &os = getStream();
  if (symbolRef.empty()) {
    os << "@<<INVALID EMPTY SYMBOL>>";
    return;
  }
  os << '@';
  printKeywordOrString(symbolRef);
}

void Type::print(raw_ostream &os) const {
  AsmPrinter::Impl(os).printType(*this);
}

void Attribute::print(raw_ostream &os, bool elideType) const {
  AsmPrinter::Impl(os).printAttribute(*this, elideType);
}

void Type::dump() const { llvm::errs() << *this << '\n'; }
void Attribute::dump() const { llvm::errs() << *this << '\n'; }

OpAsmPrinter::~OpAsmPrinter() = default;

/// Print an operation name, eliding the dialect prefix if necessary and doesn't
/// lead to ambiguities.
void OpState::printOpName(Instruction *op, OpAsmPrinter &p,
                          StringRef defaultDialect) {
  StringRef name = op->getName().getStringRef();
  if (name.starts_with((defaultDialect + ".").str()) && name.count('.') == 1)
    name = name.drop_front(defaultDialect.size() + 1);
  p.getStream() << name;
}

/// Sanitize the given name such that it can be used as a valid identifier. If
/// the string needs to be modified in any way, the provided buffer is used to
/// store the new copy,
static StringRef sanitizeIdentifier(StringRef name, SmallString<16> &buffer,
                                    StringRef allowedPunctChars = "$._-") {
  assert(!name.empty() && "Shouldn't have an empty name here");

  auto validChar = [&](char ch) {
    return llvm::isAlnum(ch) || allowedPunctChars.contains(ch);
  };

  auto copyNameToBuffer = [&] {
    for (char ch : name) {
      if (validChar(ch))
        buffer.push_back(ch);
      else if (ch == ' ')
        buffer.push_back('_');
      else
        buffer.append(llvm::utohexstr((unsigned char)ch));
    }
  };

  // Check to see if this name is valid. If it starts with a digit, then it
  // could conflict with the autogenerated numeric ID's, so add an underscore
  // prefix to avoid problems.
  if (isdigit(name[0]) || (!validChar(name[0]) && name[0] != ' ')) {
    buffer.push_back('_');
    copyNameToBuffer();
    return buffer;
  }

  // Check to see that the name consists of only valid identifier characters.
  for (char ch : name) {
    if (!validChar(ch)) {
      copyNameToBuffer();
      return buffer;
    }
  }

  // If there are no invalid characters, return the original name.
  return name;
}

void OpAsmPrinter::numberBlocks(Instruction &op, bool printGenericOpForm) {
  // Operations can customize the printing of block names in OpAsmOpInterface.
  auto setBlockNameFn = [&](Block *block, StringRef name) {
    assert(block->getParentOp() == &op &&
           "getAsmBlockNames callback invoked on a block not directly "
           "nested under the current operation");
    assert(!blockNames.count(block) && "block numbered multiple times");
    SmallString<16> tmpBuffer{"^"};
    name = sanitizeIdentifier(name, tmpBuffer);
    if (name.data() != tmpBuffer.data()) {
      tmpBuffer.append(name);
      name = tmpBuffer.str();
    }
    name = name.copy(usedNameAllocator);
    blockNames[block] = {-1, name};
  };

  if (!printGenericOpForm)
    if (auto asmInterface = dyn_cast<OpAsmOpInterface>(&op))
      asmInterface.getAsmBlockNames(setBlockNameFn);

  for (auto &region : op.getRegions()) {
    unsigned nextBlockID = 0;
    for (auto &block : region) {
      auto blockInfoIt = blockNames.insert({&block, {-1, ""}});
      if (blockInfoIt.second) {
        // This block hasn't been named through `getAsmBlockNames`, use
        // default `^bbNNN` format.
        std::string name;
        llvm::raw_string_ostream(name) << "^bb" << nextBlockID;
        blockInfoIt.first->second.name =
            StringRef(name).copy(usedNameAllocator);
      }
      blockInfoIt.first->second.ordering = nextBlockID++;
    }
  }
}

OpAsmPrinter::BlockInfo OpAsmPrinter::getBlockInfo(Block *block) {
  auto it = blockNames.find(block);
  BlockInfo invalidBlock{-1, "INVALIDBLOCK"};
  return it != blockNames.end() ? it->second : invalidBlock;
}

void OpAsmPrinter::printBlockName(Block *block) {
  getStream() << getBlockInfo(block).name;
}

void OpAsmPrinter::printSuccessor(Block *successor) {
  printBlockName(successor);
}

void OpAsmPrinter::printRegion(Region &region, bool printBlockTerminators) {
  llvm::scope_exit restoreDefaultDialect(
      [&]() { defaultDialectStack.pop_back(); });
  if (auto iface = dyn_cast_if_present<OpAsmOpInterface>(region.getParentOp()))
    defaultDialectStack.push_back(iface.getDefaultDialect());
  else
    defaultDialectStack.push_back("");

  getStream() << '{';
  increaseIndent();
  for (auto &block : region) {
    // An empty block needs a label to distinguish it from an absent block.
    if (!llvm::hasSingleElement(region) || block.empty() ||
        !block.use_empty()) {
      decreaseIndent();
      printNewline();
      printBlockName(&block);
      getStream() << ':';
      increaseIndent();
    }
    for (Instruction &op : block) {
      // Values used by another expression are printed at their use sites.
      if (!op.use_empty())
        continue;
      if (!printBlockTerminators && &op == &block.back() &&
          op.getAttrs().empty() && isa<UnknownLoc>(op.getLoc()))
        continue;
      printNewline();
      printCustomOrGenericOp(&op);
    }
  }
  decreaseIndent();
  printNewline();
  getStream() << '}';
}

void OpAsmPrinter::printOperands(OperandRange operands, bool printType) {
  llvm::interleaveComma(operands, getStream(), [&](Value value) {
    printOperand(value, {}, printType);
  });
}

void OpAsmPrinter::printBinaryOp(Value lhs, StringRef symbol, Value rhs,
                                 unsigned precedence) {
  auto printChild = [&](Value child, bool right) {
    auto syntax = dyn_cast_if_present<OpAsmOpInterface>(child.getOwner());
    bool group = false;
    if (syntax && !syntax.getAsmOperator().empty()) {
      unsigned binding = syntax.getAsmPrecedence();
      group = binding < precedence || (right && binding == precedence);
    }
    if (group)
      getStream() << '(';
    printOperand(child, right ? lhs.getType() : getExpectedType());
    if (group)
      getStream() << ')';
  };
  printChild(lhs, false);
  getStream() << ' ' << symbol << ' ';
  printChild(rhs, true);
}

void OpAsmPrinter::printOptionalAttrDictWithKeyword(
    ArrayRef<NamedAttribute> attrs, ArrayRef<StringRef> elidedAttrs) {
  if (llvm::any_of(attrs, [&](NamedAttribute attr) {
        return !llvm::is_contained(elidedAttrs, attr.getName().getValue());
      })) {
    getStream() << " attributes";
    printOptionalAttrDict(attrs, elidedAttrs);
  }
}

/// An empty flag group or a flag from a different architecture needs the
/// explicit, typed spelling to survive a round trip.
static bool canPrintFlagLists(FlagWriteAttrInterface flags) {
  auto read = flags.getReadFlags();
  auto written = flags.getWrittenFlags();
  auto undefined = flags.getUndefinedFlags();
  if (read.empty() && written.empty() && undefined.empty())
    return false;
  for (auto list : {read, written, undefined})
    for (Attribute bit : list)
      if (flags.getFlagName(bit).empty())
        return false;
  return true;
}

static void printFlagLists(raw_ostream &os, FlagWriteAttrInterface flags) {
  llvm::ListSeparator sep;
  auto print = [&](StringRef name, ArrayRef<Attribute> bits) {
    if (bits.empty())
      return;
    os << sep << name << " = [";
    llvm::interleaveComma(bits, os,
                          [&](Attribute bit) { os << flags.getFlagName(bit); });
    os << ']';
  };
  print("read", flags.getReadFlags());
  print("written", flags.getWrittenFlags());
  print("undefined", flags.getUndefinedFlags());
  if (flags.isConditional())
    os << sep << "conditional";
}

void OpAsmPrinter::printOptionalAttrDict(ArrayRef<NamedAttribute> attrs,
                                         ArrayRef<StringRef> elidedAttrs) {
  auto shouldPrint = [&](NamedAttribute attr) {
    return !llvm::is_contained(elidedAttrs, attr.getName().getValue());
  };
  auto toPrint = llvm::make_filter_range(attrs, shouldPrint);
  if (toPrint.empty())
    return;
  auto &os = getStream();
  auto reserved = [](StringRef name) {
    return name == "read" || name == "written" || name == "undefined" ||
           name == "conditional";
  };
  FlagWriteAttrInterface flags;
  if (printFlagNames) {
    for (NamedAttribute attr : toPrint) {
      StringRef name = attr.getName().getValue();
      if (reserved(name)) {
        flags = {};
        break;
      }
      if (name == "flags")
        flags = dyn_cast<FlagWriteAttrInterface>(attr.getValue());
    }
    if (flags && !canPrintFlagLists(flags))
      flags = {};
  }
  os << (flags ? " { " : " {");
  llvm::interleaveComma(toPrint, os, [&](NamedAttribute attr) {
    StringRef name = attr.getName().getValue();
    if (flags && name == "flags")
      return printFlagLists(os, flags);
    if (printFlagNames && reserved(name))
      printString(name);
    else
      printKeywordOrString(name);
    if (!isa<UnitAttr>(attr.getValue())) {
      os << " = ";
      printAttribute(attr.getValue());
    }
  });
  os << (flags ? " }" : "}");
}

void OpAsmPrinter::printFunctionalOp(Instruction *op) {
  *this << op->getName().getStringRef() << '(' << op->getOperands() << ')';
  if (!op->getNumResults() ||
      op->hasTrait<OpTrait::SameOperandsAndResultType>())
    return;
  if (op->getNumResults() == 1) {
    if (getExpectedType() != op->getResultType(0))
      *this << " : " << op->getResultType(0);
    return;
  }
  *this << " : (";
  llvm::interleaveComma(op->getResultTypes(), *this);
  *this << ')';
}

void OpAsmPrinter::printFunctionalType(Instruction *op) {
  auto types = llvm::map_range(op->getOperands(), [](Value value) {
    return value ? value.getType() : Type();
  });
  printFunctionalType(types, op->getResultTypes());
}

namespace {
class InstructionPrinter final : public AsmPrinter::Impl, public OpAsmPrinter {
public:
  InstructionPrinter(raw_ostream &os, OpPrintingFlags flags,
                     llvm::function_ref<bool(Value)> printValue = {})
      : AsmPrinter::Impl(os),
        OpAsmPrinter(static_cast<AsmPrinter::Impl &>(*this)), flags(flags),
        printValue(printValue) {}

  using OpAsmPrinter::getStream;
  using OpAsmPrinter::printAttribute;
  using OpAsmPrinter::printType;

  Type getExpectedType() const override { return expectedType; }

  void printOperand(Value value, Type expected = {},
                    bool printType = true) override {
    llvm::SaveAndRestore<Type> guard(expectedType, expected);
    if (!value) {
      os << "<<NULL VALUE>>";
      return;
    }
    if (printValue && printValue(value))
      return;
    if (auto result = dyn_cast<OpResult>(value)) {
      Instruction *owner = result.getOwner();
      printCustomOrGenericOp(owner);
      if (owner->getNumResults() > 1)
        os << '#' << result.getResultNumber();
      return;
    }
    if (!flags.shouldPrintGenericOpForm() &&
        InstructionName::lookup(value.getName(), value.getContext()))
      printString(value.getName());
    else
      printKeywordOrString(value.getName());
    if (printType && !flags.shouldPrintGenericOpForm() &&
        (flags.shouldPrintInputTypes() ||
         (!flags.shouldPrintPretty() &&
          value.getStorage().getType() != value.getType())))
      os << " : " << value.getType();
  }

  void printCustomOrGenericOp(Instruction *op) override {
    if (!active.insert(op).second) {
      os << "<<CYCLE>>";
      return;
    }
    auto print = op->getName().getPrintAssemblyFn();
    if (print && !flags.shouldPrintGenericOpForm()) {
      if (op->getNumRegions() && numbered.insert(op).second)
        numberBlocks(*op, /*printGenericOpForm=*/false);
      if (flags.shouldPrintPretty())
        if (auto iface = dyn_cast<OpAsmOpInterface>(op);
            iface && iface.printPretty(*this)) {
          printOptionalLocationSpecifier(op->getLoc());
          active.erase(op);
          return;
        }
      bool grouped =
          op->getNumResults() == 1 &&
          (!op->getAttrs().empty() ||
           (flags.shouldPrintDebugInfo() && !isa<UnknownLoc>(op->getLoc())));
      if (grouped)
        os << '(';
      llvm::SaveAndRestore<bool> guard(printFlagNames, isa<FlagsInterface>(op));
      print(op, *this, defaultDialectStack.back());
      printOptionalLocationSpecifier(op->getLoc());
      if (grouped)
        os << ')';
      active.erase(op);
      return;
    }
    printGenericOp(op);
    printOptionalLocationSpecifier(op->getLoc());
    active.erase(op);
  }

  void printGenericOp(Instruction *op, bool printOpName = true) override {
    if (op->getNumRegions() && numbered.insert(op).second)
      numberBlocks(*op, /*printGenericOpForm=*/true);
    llvm::SaveAndRestore<OpPrintingFlags> guard(flags);
    llvm::SaveAndRestore<bool> names(printFlagNames, false);
    flags.printGenericOpForm();
    if (printOpName)
      printString(op->getName().getStringRef());
    os << '(';
    printOperands(op->getOperands());
    os << ')';
    if (op->getNumSuccessors()) {
      os << '[';
      llvm::interleaveComma(op->getSuccessors(), os, [&](Block *successor) {
        printBlockName(successor);
      });
      os << ']';
    }
    op->getName().printProperties(op, *this);
    if (op->getNumRegions()) {
      os << " (";
      llvm::interleaveComma(op->getRegions(), os,
                            [&](Region &region) { printRegion(region); });
      os << ')';
    }
    printOptionalAttrDict(op->getAttrs());
    os << " : ";
    printFunctionalType(op);
  }

  void printOptionalLocationSpecifier(Location loc) override {
    if (flags.shouldPrintDebugInfo() && !isa<UnknownLoc>(loc))
      os << ' ' << loc;
  }

private:
  llvm::SmallPtrSet<Instruction *, 4> numbered;
  OpPrintingFlags flags;
  llvm::function_ref<bool(Value)> printValue;
  Type expectedType;
  llvm::SmallPtrSet<Instruction *, 8> active;
};
} // namespace

static OpPrintingFlags getPrintingFlags(Instruction *op,
                                        OpPrintingFlags flags) {
  if (!flags.shouldPrintGenericOpForm() && !flags.shouldAssumeVerified()) {
    ScopedDiagnosticHandler handler(op->getContext(), [](Diagnostic &) {});
    if (failed(verify(op)))
      flags.printGenericOpForm();
  }
  return flags;
}

void Instruction::print(raw_ostream &os, OpPrintingFlags flags) {
  InstructionPrinter(os, getPrintingFlags(this, flags))
      .printCustomOrGenericOp(this);
}

void Instruction::dump() {
  print(llvm::errs(), OpPrintingFlags().printGenericOpForm().enableDebugInfo());
  llvm::errs() << '\n';
}

void Instruction::dumpPretty() {
  print(llvm::errs(), OpPrintingFlags().printPretty());
  llvm::errs() << '\n';
}

void Value::print(raw_ostream &os) const { print(os, {}); }

void Value::print(raw_ostream &os, const OpPrintingFlags &flags,
                  llvm::function_ref<bool(Value)> printOperand) const {
  auto *owner = *this ? getOwner() : nullptr;
  InstructionPrinter printer(os, owner ? getPrintingFlags(owner, flags) : flags,
                             printOperand);
  printer.printOperand(*this);
}

void Value::dump() const {
  print(llvm::errs(), OpPrintingFlags().printGenericOpForm().enableDebugInfo());
  llvm::errs() << '\n';
}

void Value::dumpPretty() const {
  print(llvm::errs(), OpPrintingFlags().printPretty());
  llvm::errs() << '\n';
}

raw_ostream &bir::operator<<(raw_ostream &os, Value value) {
  value.print(os);
  return os;
}

//===--------------------------------------------------------------------===//
// Custom printers
//===--------------------------------------------------------------------===//
namespace bir {
void printDimensionList(OpAsmPrinter &printer, Instruction *op,
                        ArrayRef<int64_t> dimensions) {
  if (dimensions.empty())
    printer << "[";
  printer.printDimensionList(dimensions);
  if (dimensions.empty())
    printer << "]";
}

ParseResult parseDimensionList(OpAsmParser &parser,
                               DenseI64ArrayAttr &dimensions) {
  // Empty list case denoted by "[]".
  if (succeeded(parser.parseOptionalLSquare())) {
    if (failed(parser.parseRSquare()))
      return failure();
    dimensions =
        DenseI64ArrayAttr::get(parser.getContext(), ArrayRef<int64_t>());
    return success();
  }

  // Non-empty list case.
  SmallVector<int64_t> shapeArr;
  if (failed(parser.parseDimensionList(shapeArr, true, false)))
    return failure();
  if (shapeArr.empty()) {
    return parser.emitError(parser.getCurrentLocation())
           << "Failed parsing dimension list. Did you mean an empty list? It "
              "must be denoted by \"[]\".";
  }
  dimensions = DenseI64ArrayAttr::get(parser.getContext(), shapeArr);
  return success();
}
} // namespace bir

//===----------------------------------------------------------------------===//
// Resources
//===----------------------------------------------------------------------===//

AsmParsedResourceEntry::~AsmParsedResourceEntry() = default;
AsmResourceBuilder::~AsmResourceBuilder() = default;
AsmResourceParser::~AsmResourceParser() = default;
AsmResourcePrinter::~AsmResourcePrinter() = default;

StringRef bir::toString(AsmResourceEntryKind kind) {
  switch (kind) {
  case AsmResourceEntryKind::Blob:
    return "blob";
  case AsmResourceEntryKind::Bool:
    return "bool";
  case AsmResourceEntryKind::String:
    return "string";
  }
  llvm_unreachable("unknown AsmResourceEntryKind");
}

AsmResourceParser &FallbackAsmResourceMap::getParserFor(StringRef key) {
  std::unique_ptr<ResourceCollection> &collection = keyToResources[key.str()];
  if (!collection)
    collection = std::make_unique<ResourceCollection>(key);
  return *collection;
}

std::vector<std::unique_ptr<AsmResourcePrinter>>
FallbackAsmResourceMap::getPrinters() {
  std::vector<std::unique_ptr<AsmResourcePrinter>> printers;
  for (auto &it : keyToResources) {
    ResourceCollection *collection = it.second.get();
    auto buildValues = [=](Block *op, AsmResourceBuilder &builder) {
      return collection->buildResources(op, builder);
    };
    printers.emplace_back(
        AsmResourcePrinter::fromCallable(collection->getName(), buildValues));
  }
  return printers;
}

LogicalResult FallbackAsmResourceMap::ResourceCollection::parseResource(
    AsmParsedResourceEntry &entry) {
  switch (entry.getKind()) {
  case AsmResourceEntryKind::Blob: {
    FailureOr<AsmResourceBlob> blob = entry.parseAsBlob();
    if (failed(blob))
      return failure();
    resources.emplace_back(entry.getKey(), std::move(*blob));
    return success();
  }
  case AsmResourceEntryKind::Bool: {
    FailureOr<bool> value = entry.parseAsBool();
    if (failed(value))
      return failure();
    resources.emplace_back(entry.getKey(), *value);
    break;
  }
  case AsmResourceEntryKind::String: {
    FailureOr<std::string> str = entry.parseAsString();
    if (failed(str))
      return failure();
    resources.emplace_back(entry.getKey(), std::move(*str));
    break;
  }
  }
  return success();
}

void FallbackAsmResourceMap::ResourceCollection::buildResources(
    Block *op, AsmResourceBuilder &builder) const {
  for (const auto &entry : resources) {
    if (const auto *value = std::get_if<AsmResourceBlob>(&entry.value))
      builder.buildBlob(entry.key, *value);
    else if (const auto *value = std::get_if<bool>(&entry.value))
      builder.buildBool(entry.key, *value);
    else if (const auto *value = std::get_if<std::string>(&entry.value))
      builder.buildString(entry.key, *value);
    else
      llvm_unreachable("unknown AsmResourceEntryKind");
  }
}

namespace {
/// This class represents a resource builder implementation for the BIR
/// textual assembly format.
class ResourceBuilder : public AsmResourceBuilder {
public:
  using ValueFn = llvm::function_ref<void(raw_ostream &)>;
  // `sizeHint` is the exact number of characters `valueFn` will write, or -1
  // if unknown, so the char limit can be applied before paying the cost of
  // invoking `valueFn` (e.g. hex-encoding a large blob).
  using PrintFn =
      llvm::function_ref<void(StringRef, ValueFn, int64_t sizeHint)>;

  ResourceBuilder(PrintFn printFn) : printFn(printFn) {}
  ~ResourceBuilder() override = default;

  void buildBool(StringRef key, bool data) final {
    printFn(
        key, [&](raw_ostream &os) { os << (data ? "true" : "false"); },
        /*sizeHint=*/-1);
  }

  void buildString(StringRef key, StringRef data) final {
    printFn(
        key,
        [&](raw_ostream &os) {
          os << "\"";
          llvm::printEscapedString(data, os);
          os << "\"";
        },
        /*sizeHint=*/-1);
  }

  void buildBlob(StringRef key, ArrayRef<char> data,
                 uint32_t dataAlignment) final {
    // Two hex chars per byte of the alignment word and the data, plus the
    // `"0x`/`"` wrapping; exact, so the limit can be checked pre-encoding.
    int64_t sizeHint = 2 * int64_t(sizeof(dataAlignment) + data.size()) + 4;
    printFn(
        key,
        [&](raw_ostream &os) {
          // Store the blob in a hex string containing the alignment and the
          // data.
          llvm::support::ulittle32_t dataAlignmentLE(dataAlignment);
          os << "\"0x"
             << llvm::toHex(
                    StringRef(reinterpret_cast<char *>(&dataAlignmentLE),
                              sizeof(dataAlignment)))
             << llvm::toHex(StringRef(data.data(), data.size())) << "\"";
        },
        sizeHint);
  }

private:
  PrintFn printFn;
};
} // namespace

void AsmState::print(raw_ostream &os) {
  dialectResources.clear();
  for (Instruction &op : *block) {
    if (!op.use_empty())
      continue;
    InstructionPrinter opPrinter(os, getPrintingFlags(&op, flags));
    opPrinter.state = this;
    opPrinter.printCustomOrGenericOp(&op);
    os << '\n';
  }

  bool hadResource = false;
  bool needResourceComma = false;
  AsmPrinter::Impl impl(os);
  AsmPrinter printer(impl);
  auto processProvider = [&](StringRef dictName, StringRef name, auto &provider,
                             auto &&...providerArgs) {
    bool hadEntry = false;
    auto printFn = [&](StringRef key, ResourceBuilder::ValueFn valueFn,
                       int64_t sizeHint) {
      if (!std::exchange(hadEntry, true)) {
        if (!std::exchange(hadResource, true)) {
          os << (needResourceComma ? ",\n" : "{-#\n");
          os << "  " << dictName << "_resources: {\n";
        } else {
          os << ",\n";
        }
        os << "    " << name << ": {\n";
      } else {
        os << ",\n";
      }
      os << "      ";
      printer.printKeywordOrString(key);
      os << ": ";
      valueFn(os);
    };
    ResourceBuilder entryBuilder(printFn);
    provider.buildResources(block, providerArgs..., entryBuilder);
    if (hadEntry)
      os << "\n    }";
  };
  for (auto &[dialect, handles] : dialectResources)
    processProvider("dialect", dialect->getNamespace(), *dialect, handles);
  if (hadResource)
    os << "\n  }";

  needResourceComma = hadResource;
  hadResource = false;
  for (const auto &printer : printers)
    processProvider("external", printer->getName(), *printer);
  if (hadResource)
    os << "\n  }";
  if (needResourceComma || hadResource)
    os << "\n#-}\n";
}
