//===- AsmPrinter.cpp - Assembly printer ----------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/Location.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/ADT/StringExtras.h"

using namespace bir;

class AsmPrinter::Impl {
public:
  explicit Impl(raw_ostream &os) : os(os) {}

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
  if (auto dict = dyn_cast<DictionaryAttr>(attr)) {
    os << '{';
    llvm::interleaveComma(dict, os, [&](NamedAttribute named) {
      StringRef name = named.getName().getValue();
      if (isBareIdentifier(name))
        os << name;
      else
        printEscapedString(name);
      os << " = ";
      printAttribute(named.getValue());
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
    if (intAttr.getValue().getBitWidth() == 1) {
      os << (intAttr.getValue().getBoolValue() ? "true" : "false");
      return;
    }
    intAttr.getValue().print(os, /*isSigned=*/true);
  } else if (auto strAttr = dyn_cast<StringAttr>(attr)) {
    printEscapedString(strAttr.getValue());
    type = strAttr.getType();
  } else {
    os << "<<UNKNOWN ATTRIBUTE>>";
    return;
  }
  if (!elideType && !isa<NoneType>(type)) {
    os << " : ";
    printType(type);
  }
}

AsmPrinter::~AsmPrinter() = default;
raw_ostream &AsmPrinter::getStream() const { return impl->getStream(); }
void AsmPrinter::printNewline() { impl->printNewline(); }
void AsmPrinter::increaseIndent() { impl->increaseIndent(); }
void AsmPrinter::decreaseIndent() { impl->decreaseIndent(); }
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

void Type::print(raw_ostream &os) const {
  AsmPrinter::Impl(os).printType(*this);
}

void Attribute::print(raw_ostream &os, bool elideType) const {
  AsmPrinter::Impl(os).printAttribute(*this, elideType);
}

void Type::dump() const { llvm::errs() << *this << '\n'; }
void Attribute::dump() const { llvm::errs() << *this << '\n'; }
