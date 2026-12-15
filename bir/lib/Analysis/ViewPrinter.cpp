//===- ViewPrinter.cpp - Print analysis views -----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/SSA.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/Support/Format.h"

using namespace bir;

namespace {
class ViewPrinter {
public:
  ViewPrinter(const SSAInfo &ssa, raw_ostream &os) : ssa(ssa), os(os) {}
  void print();

private:
  void printName(SSAValue def);
  void printExpression(Value value);
  void printStatement(SSAView view);
  void printEdge(CFGBlock *from, CFGBlock *to);
  const SSAInfo &ssa;
  raw_ostream &os;
};
} // namespace

void ViewPrinter::printName(SSAValue def) {
  os << (def.getStorage() ? def.getStorage().getName() : StringRef("mem"))
     << '.' << def.getVersion();
}

void ViewPrinter::printExpression(Value value) {
  value.print(os, OpPrintingFlags().assumeVerified(), [&](Value operand) {
    auto *op = operand.getOwner();
    if (!op)
      return false;
    SSAView view = op->getSSA();
    if (!view)
      return false;
    auto load = dyn_cast<LoadOpInterface>(op);
    if (!load)
      return false;
    Value source = load.getSource();
    auto def = view.getRead(source.getOwner() ? Value() : source);
    if (!def)
      return false;
    if (!def.isMemory()) {
      printName(def);
      return true;
    }
    os << "load(";
    printName(def);
    os << ", ";
    printExpression(source);
    os << ')';
    return true;
  });
}

void ViewPrinter::printStatement(SSAView view) {
  Instruction *op = view.getIL();
  if (auto loc = dyn_cast<ByteRangeLoc>(op->getLoc()))
    os << llvm::format_hex(loc.getOffset(), 0) << ' ';
  auto accesses = view.getAccesses();
  if (auto store = dyn_cast<StoreOpInterface>(op);
      store && !accesses.empty() && accesses.back().access.operation == op &&
      accesses.back().access.kind == StorageAccess::Write &&
      accesses.back().access.reference == store.getDestination()) {
    const auto &write = accesses.back();
    printName(write.output);
    os << " = ";
    if (write.input) {
      os << "store(";
      printName(write.input);
      os << ", ";
      printExpression(store.getDestination());
      os << ", ";
    }
    printExpression(store.getSource());
    if (write.input)
      os << ')';
    return;
  }
  os << op->getName().getStringRef();
  if (op->getNumOperands()) {
    os << '(';
    llvm::interleaveComma(op->getOperands(), os,
                          [&](Value operand) { printExpression(operand); });
    os << ')';
  }
  for (auto &entry : accesses) {
    if (entry.access.operation != op)
      continue;
    if (entry.output) {
      os << (entry.output.isClobber() ? " clobber " : " write ");
      printName(entry.output);
    } else {
      os << " read ";
      printName(entry.input);
    }
  }
}

void ViewPrinter::printEdge(CFGBlock *from, CFGBlock *to) {
  to->printAsOperand(os);
  auto operands = ssa.getSuccessorOperands(from, to);
  if (!operands.empty()) {
    os << '(';
    llvm::interleaveComma(operands, os, [&](auto def) { printName(def); });
    os << ')';
  }
}

void ViewPrinter::print() {
  auto &graph = ssa.getGraph();
  if (!graph.empty() && !ssa.getArguments(&graph.front()).empty()) {
    os << "entry -> ";
    printEdge(nullptr, &graph.front());
    os << '\n';
  }
  for (auto &block : graph) {
    block.printAsOperand(os);
    auto arguments = ssa.getArguments(&block);
    if (!arguments.empty()) {
      os << '(';
      llvm::interleaveComma(arguments, os, [&](auto arg) {
        printName(arg);
        if (arg.isMemory())
          os << " : memory";
        else
          os << " : " << arg.getType();
      });
      os << ')';
    }
    os << ":\n";
    for (auto *statement : block.getInstructions()) {
      auto view = statement->getSSA();
      if (!view) {
        os << "  unreachable\n";
        break;
      }
      os << "  ";
      printStatement(view);
      os << '\n';
    }
    if (!block.getSuccessors().empty()) {
      os << "  -> ";
      llvm::interleaveComma(block.getSuccessors(), os,
                            [&](auto *succ) { printEdge(&block, succ); });
      os << '\n';
    }
  }
}

void SSAInfo::print(raw_ostream &os) const { ViewPrinter(*this, os).print(); }
