//===- ViewPrinter.cpp - Print analysis views -----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/Support/Format.h"

using namespace bir;

namespace {
class ViewPrinter {
public:
  ViewPrinter(const SSAInfo &ssa, raw_ostream &os, const MILInfo *mil = nullptr)
      : ssa(ssa), os(os), mil(mil) {}
  void print();

private:
  void printName(SSAValue def);
  void printExpression(Value value);
  void printStatement(SSAView view);
  void printEdge(CFGBlock *from, CFGBlock *to);
  const SSAInfo &ssa;
  raw_ostream &os;
  const MILInfo *mil;
  Instruction *statement = nullptr;
};
} // namespace

void Variable::printAsOperand(raw_ostream &os) const {
  switch (kind) {
  case Argument:
    os << "arg";
    break;
  case Temporary:
    os << "t";
    break;
  case Local:
    os << "local";
    break;
  }
  os << number;
}

void ViewPrinter::printName(SSAValue def) {
  if (mil)
    if (auto *variable = mil->getVariable(def))
      return variable->printAsOperand(os);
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
    // A later reference to the identical expression can name the earlier
    // result. Never substitute the binding into its own initializer.
    if (mil && view.getStatement() != statement) {
      auto *temp = mil->getTemporary(operand);
      if (temp && temp->definition &&
          temp->definition.getOwner() == view.getStatement()) {
        temp->printAsOperand(os);
        return true;
      }
    }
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
    if (mil) {
      if (auto *local = mil->getLocal(source)) {
        local->printAsOperand(os);
        return true;
      }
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
  statement = op;
  if (auto loc = dyn_cast<ByteRangeLoc>(op->getLoc()))
    os << llvm::format_hex(loc.getOffset(), 0) << ' ';
  auto accesses = view.getAccesses();
  if (auto store = dyn_cast<StoreOpInterface>(op);
      store && !accesses.empty() && accesses.back().access.getOwner() == op &&
      accesses.back().access.getKind() == StorageAccess::Write &&
      accesses.back().access.getReference() == store.getDestination()) {
    if (mil) {
      if (auto *local = mil->getLocal(store.getDestination())) {
        local->printAsOperand(os);
        os << " = ";
        printExpression(store.getSource());
        return;
      }
    }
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
    if (entry.access.getOwner() != op)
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
  if (!graph.empty() && !graph.front().getArguments().empty()) {
    os << "entry -> ";
    printEdge(nullptr, &graph.front());
    os << '\n';
  }
  for (auto &block : graph) {
    block.printAsOperand(os);
    auto arguments = block.getArguments();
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

void MILInfo::print(raw_ostream &os) const {
  ViewPrinter(ssa, os, this).print();
}
