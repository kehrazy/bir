//===- bir-lift.cpp - Lift instruction streams to BIR ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Architecture/RISCV/RISCVOptions.h"
#include "bir/Architecture/X86/X86.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/IR/Verifier.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;

#ifdef BIR_INCLUDE_TESTS
namespace test {
LogicalResult checkDataFlow(const SSAInfo &);
LogicalResult checkExecution(const MILInfo &, ArrayRef<Value> liveOuts,
                             StringRef path, Location loc);
} // namespace test
#endif

namespace cl = llvm::cl;

namespace {
#ifdef BIR_INCLUDE_TESTS
cl::opt<std::string> testExecution(
    "test-execute", cl::Hidden,
    cl::desc("Compare the MIL view with recorded execution results"));
#endif
enum class View { IL, CFG, SSA, Stack, Types, MIL };
cl::opt<View>
    view("view", cl::desc("Display an analysis view"),
         cl::values(clEnumValN(View::MIL, "mil",
                               "Arguments, temporaries and stack objects"),
                    clEnumValN(View::IL, "il", "Addressed instructions"),
                    clEnumValN(View::Types, "types",
                               "Observed types and inferred roles"),
                    clEnumValN(View::Stack, "stack", "Stack-relative accesses"),
                    clEnumValN(View::SSA, "ssa", "Storage and memory SSA"),
                    clEnumValN(View::CFG, "cfg",
                               "Control flow, dominance and loops")));
cl::list<std::string>
    argumentNames("arg", cl::CommaSeparated,
                  cl::desc("Known argument inputs in declaration order"));
cl::list<std::string>
    liveOutNames("live-out", cl::CommaSeparated,
                 cl::desc("Storage observed by the caller at each return"));
cl::opt<std::string> stackPointer("stack-pointer",
                                  cl::desc("Override the entry stack pointer"));
cl::opt<std::string> inputFilename(cl::Positional, cl::desc("<input file>"),
                                   cl::init("-"));
cl::opt<bool>
    hexBytes("hex", cl::desc("Read hexadecimal bytes instead of binary data"));
cl::opt<uint64_t> baseAddress("base-address",
                              cl::desc("Address of the first byte"));
cl::opt<bool> showInst("show-inst",
                       cl::desc("Show the decoded instruction class and form"));
cl::opt<bool>
    printGeneric("bir-print-op-generic",
                 cl::desc("Print generic assembly with types and locations"));
} // namespace

/// Accept the contiguous and comma-separated hex strings used by llvm-mc.
/// Diagnose invalid pairs at their position in the text, before decoding.
static LogicalResult readHex(llvm::SourceMgr &mgr, StringRef input,
                             llvm::SmallVectorImpl<uint8_t> &bytes) {
  while (!(input = input.ltrim(" \t\r\n,")).empty()) {
    if (input.starts_with("#") || input.starts_with("//")) {
      input = input.substr(input.find('\n'));
      continue;
    }
    if (input.size() < 2 || !llvm::isHexDigit(input[0]) ||
        !llvm::isHexDigit(input[1])) {
      mgr.PrintMessage(llvm::SMLoc::getFromPointer(input.data()),
                       llvm::SourceMgr::DK_Error, "expected two hex digits");
      return failure();
    }
    bytes.push_back(llvm::hexDigitValue(input[0]) << 4 |
                    llvm::hexDigitValue(input[1]));
    input = input.drop_front(2);
  }
  return success();
}

static void printCFG(ControlFlowGraph &graph, raw_ostream &os) {
  DominatorTree tree(graph);
  CFGLoopInfo loops(tree);
  for (CFGBlock &block : graph) {
    block.printAsOperand(os);
    if (auto *node = tree.getNode(&block)) {
      if (auto *idom = node->getIDom())
        idom->getBlock()->printAsOperand(os << " idom ");
      if (auto *loop = loops.getLoopFor(&block)) {
        loop->getHeader()->printAsOperand(os << (graph.hasIndirectControlFlow()
                                                     ? " possible-loop "
                                                     : " loop "));
        os << " depth " << loop->getLoopDepth();
      }
    } else {
      os << " unreachable";
    }
    os << " ->";
    for (auto *succ : block.getSuccessors())
      succ->printAsOperand(os << ' ');
    if (block.hasUnknownSuccessor())
      os << " ?";
    if (auto external = block.getExternalTarget())
      os << " external " << llvm::format_hex(*external, 0);
    os << '\n';
    for (Instruction *op : block.getInstructions()) {
      if (auto loc = dyn_cast<ByteRangeLoc>(op->getLoc()))
        os << "  " << llvm::format_hex(loc.getOffset(), 0) << ' ';
      os << op->getName().getStringRef() << '\n';
    }
  }
}

static LogicalResult printAnalysis(Architecture *arch,
                                   ArrayRef<Instruction *> instructions) {
  ControlFlowGraph graph(instructions);
  if (view == View::CFG) {
    printCFG(graph, llvm::outs());
    return success();
  }
  auto loc = UnknownLoc::get(arch->getContext());
  auto resolveInputs =
      [&](const cl::list<std::string> &names, StringRef kind,
          llvm::SmallVectorImpl<Value> &values) -> LogicalResult {
    for (StringRef name : names) {
      Value input = arch->lookupInput(name);
      if (!input || input.getOwner())
        return emitError(loc)
               << "invalid " << kind << " input '" << name << "'";
      if (llvm::is_contained(values, input))
        return emitError(loc)
               << "duplicate " << kind << " input '" << name << "'";
      values.push_back(input);
    }
    return success();
  };
  SmallVector<Value> liveOuts;
  if (failed(resolveInputs(liveOutNames, "live-out", liveOuts)))
    return failure();

  DominatorTree tree(graph);
  SSAInfo ssa(graph, tree, arch->getAsObject(), liveOuts);
#ifdef BIR_INCLUDE_TESTS
  if (failed(test::checkDataFlow(ssa)))
    return failure();
#endif
  if (view == View::SSA) {
    ssa.print(llvm::outs());
    return success();
  }
  std::optional<StackAnalysis> stack;
  if (auto model = dyn_cast<HasStackInterface>(arch->getAsObject())) {
    Value sp = stackPointer.empty() ? model.getStackPointer()
                                    : arch->lookupInput(stackPointer);
    if (!sp || sp.getOwner() || !isa<IntegerType>(sp.getType()))
      return emitError(loc)
             << "invalid stack pointer '" << stackPointer.getValue() << "'";
    stack.emplace(ssa, model, sp);
  } else if (view == View::Stack || !stackPointer.empty()) {
    return emitError(loc) << "architecture '" << arch->getName()
                          << "' does not implement HasStackInterface";
  }
  if (view == View::Types) {
    TypeInference(ssa, stack ? &*stack : nullptr).print(llvm::outs());
    return success();
  }
  if (view == View::Stack) {
    stack->print(llvm::outs());
    return success();
  }

  SmallVector<Value> arguments;
  if (failed(resolveInputs(argumentNames, "argument", arguments)))
    return failure();
  MILInfo mil(ssa, arguments, stack ? &*stack : nullptr);
#ifdef BIR_INCLUDE_TESTS
  if (testExecution.getNumOccurrences())
    return test::checkExecution(mil, liveOuts, testExecution, loc);
#endif
  mil.print(llvm::outs());
  return success();
}

/// Keep one stream across instruction boundaries so that conditional effects
/// see preceding flag writes. A decode failure has no reliable next address.
template <typename Arch, typename Lift>
static LogicalResult liftStream(Arch *arch, ArrayRef<uint8_t> bytes,
                                Lift lift) {
  OpBuilder builder(arch->getContext());
  OpPrintingFlags flags;
  flags.assumeVerified()
      .printGenericOpForm(printGeneric)
      .enableDebugInfo(printGeneric);
  SmallVector<Instruction *> instructions;
  for (size_t offset = 0; offset < bytes.size();) {
    auto inst = arch->decode(bytes.drop_front(offset), baseAddress + offset);
    if (failed(inst))
      return failure();
    auto root = lift(*inst, builder);
    if (failed(root) || failed(verify(*root)))
      return failure();
    offset += inst->loc.getLength();
    if (view != View::IL) {
      instructions.push_back(*root);
      continue;
    }
    if (showInst) {
      llvm::outs() << "// " << inst->getMnemonic();
      if constexpr (std::is_same_v<Arch, X86>)
        llvm::outs() << ' ' << inst->getIFormName();
      llvm::outs() << '\n';
    }
    if (view.getNumOccurrences())
      llvm::outs() << llvm::format_hex(inst->loc.getOffset(), 0) << ' ';
    (*root)->getIL()->print(llvm::outs(), flags);
    llvm::outs() << '\n';
  }
  if (view != View::IL)
    return printAnalysis(arch, instructions);
  return success();
}

static LogicalResult lift(Architecture *arch, ArrayRef<uint8_t> bytes) {
  return llvm::TypeSwitch<Architecture *, LogicalResult>(arch)
      .Case<X86>([&](X86 *x86) {
        X86::InstructionStream stream(*x86);
        return liftStream(x86, bytes, [&](const auto &inst, OpBuilder &b) {
          return stream.lift(inst, b);
        });
      })
      .Case<RISCV>([&](RISCV *riscv) {
        return liftStream(riscv, bytes, [](const auto &inst, OpBuilder &b) {
          return inst.lift(b);
        });
      })
      .Default([](Architecture *arch) -> LogicalResult {
        return emitError(UnknownLoc::get(arch->getContext()))
               << "no lifter for architecture '" << arch->getName() << "'";
      });
}

int main(int argc, char **argv) {
  llvm::InitLLVM init(argc, argv);
  registerX86Architecture();
  registerRISCVArchitecture();
  ArchitectureCLParser architecture("arch", "Architecture to decode");
  cl::ParseCommandLineOptions(argc, argv, "BIR instruction lifter\n");
  BIRContext context;
  Location loc = UnknownLoc::get(&context);
#ifdef BIR_INCLUDE_TESTS
  if (testExecution.getNumOccurrences() && view != View::MIL) {
    emitError(loc) << "--test-execute requires --view=mil";
    return 1;
  }
#endif
  DialectRegistry registry;
  if (failed(architecture.addToRegistry(registry, loc, /*defaultArch=*/"x86")))
    return 1;
  Architecture *arch = registry.loadArchitecture(&context);
  auto input = llvm::MemoryBuffer::getFileOrSTDIN(inputFilename);
  if (!input) {
    emitError(loc) << inputFilename.getValue() << ": "
                   << input.getError().message();
    return 1;
  }
  StringRef data = (*input)->getBuffer();
  if (!hexBytes)
    return failed(lift(arch, llvm::arrayRefFromStringRef(data)));

  llvm::SourceMgr mgr;
  mgr.AddNewSourceBuffer(std::move(*input), llvm::SMLoc());
  SmallVector<uint8_t> bytes;
  return failed(readHex(mgr, data, bytes)) || failed(lift(arch, bytes));
}
