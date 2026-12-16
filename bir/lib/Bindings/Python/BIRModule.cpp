//===- BIRModule.cpp - Python bindings for BIR ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Architecture/RISCV/RISCV.h"
#include "bir/Architecture/X86/X86Architecture.h"
#include "bir/AsmParser/AsmParserState.h"
#include "bir/IR/Verifier.h"
#include "bir/InitAllDialects.h"
#include "bir/Parser/Parser.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
#include <nanobind/nanobind.h>
#include <nanobind/stl/map.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/unique_ptr.h>

using namespace bir;
namespace nb = nanobind;
using namespace nb::literals;

namespace {
/// The context owns all expressions. Destroy the attached views before
/// releasing the block and its context, including on a failed import.
struct Program {
  BIRContext context;
  Block block;
  SmallVector<Instruction *> instructions;
  llvm::StringMap<Instruction *> labels;
  std::optional<ControlFlowGraph> graph;
  std::optional<DominatorTree> tree;
  std::optional<CFGLoopInfo> loops;
  std::optional<SSAInfo> ssa;
  std::optional<MILInfo> mil;

  void analyze(Architecture *arch) {
    graph.emplace(instructions);
    tree.emplace(*graph);
    loops.emplace(*tree);
    ssa.emplace(*graph, *tree, arch ? arch->getAsObject() : Object());
    mil.emplace(*ssa);
  }
};

/// A collection can be discarded immediately after indexing. Each element
/// must therefore keep the owner alive independently of the Python list.
template <typename Owner, typename Range>
nb::list borrow(Owner &owner, Range &&items) {
  nb::object parent = nb::find(&owner);
  nb::list result;
  for (auto *item : items)
    result.append(nb::cast(item, nb::rv_policy::reference_internal, parent));
  return result;
}

template <typename Owner, typename Range>
nb::list values(Owner &owner, Range &&range) {
  return borrow(owner,
                llvm::map_range(range, [](auto v) { return v.getImpl(); }));
}

using Labels = std::map<std::string, uint64_t>;

static std::unique_ptr<Program>
parse(const std::string &text, DialectRegistry registry, const Labels &labels) {
  auto program = std::make_unique<Program>();
  registerAllDialects(registry);
  ParserConfig config(&program->context, registry);
  std::string message;
  ScopedDiagnosticHandler handler(&program->context, [&](Diagnostic &diag) {
    message += diag.str() + "\n";
  });
  llvm::SourceMgr source;
  source.AddNewSourceBuffer(llvm::MemoryBuffer::getMemBuffer(text), SMLoc());
  AsmParserState state;
  if (failed(parseSourceFile(source, &program->block, config,
                             labels.empty() ? nullptr : &state)))
    throw nb::value_error(message.c_str());
  // Source ranges refer to the spelling in this file. They remain distinct
  // from byte locations that may have been imported with the assembly.
  for (const auto &[name, offset] : labels) {
    if (offset >= text.size())
      throw nb::value_error(("source offset out of range for " + name).c_str());
    const char *point = text.data() + offset;
    for (const auto &def : state.getOpDefs())
      if (def.loc.Start.getPointer() <= point &&
          point < def.loc.End.getPointer())
        program->labels.try_emplace(name, def.op);
    if (!program->labels.contains(name))
      throw nb::value_error(("no operation at " + name).c_str());
  }
  for (Instruction &op : program->block)
    if (op.use_empty())
      program->instructions.push_back(&op);
  auto arches = config.getArchitectures();
  program->analyze(arches.empty() ? nullptr : arches.front());
  return program;
}

static std::unique_ptr<Program> lift(nb::bytes code,
                                     const DialectRegistry &registry,
                                     uint64_t address, const Labels &labels) {
  auto program = std::make_unique<Program>();
  auto &context = program->context;
  X86::registerLifter(context);
  ParserConfig config(&context, registry);
  if (config.getArchitectures().size() != 1)
    throw nb::value_error("expected one architecture");
  Architecture *arch = config.getArchitectures().front();
  auto lifter = dyn_cast<LiftingInterface>(arch->getAsObject());
  if (!lifter)
    throw nb::value_error("architecture has no lifting interface");
  std::string message;
  ScopedDiagnosticHandler handler(
      &context, [&](Diagnostic &diag) { message += diag.str() + "\n"; });
  OpBuilder builder(&context);
  auto emit = [&](Instruction *op, StringRef, StringRef) {
    if (failed(verify(op)))
      return failure();
    program->instructions.push_back(op);
    return success();
  };
  auto bytes = ArrayRef(static_cast<const uint8_t *>(code.data()), code.size());
  if (failed(lifter.lift(bytes, address, builder, emit)))
    throw nb::value_error(message.c_str());
  for (const auto &[name, pc] : labels) {
    for (Instruction *op : program->instructions) {
      auto loc = dyn_cast<ByteRangeLoc>(op->getLoc());
      if (!loc || loc.getOffset() != pc)
        continue;
      if (!program->labels.try_emplace(name, op).second)
        throw nb::value_error(("multiple statements at " + name).c_str());
    }
    if (!program->labels.contains(name))
      throw nb::value_error(("no statement at " + name).c_str());
  }
  program->analyze(arch);
  return program;
}

/// Named queries on a statement include its expressions. Reject ambiguous
/// reads so tests never depend on the traversal order of those expressions.
static SSAValue::Impl *lookupAccess(SSAView view, StringRef name,
                                    SSAValue SSAAccess::*field) {
  auto effects = view.getIL() == view.getStatement()
                     ? view.getInfo().getAccesses(view.getStatement())
                     : view.getAccesses();
  SSAValue result;
  for (const auto &access : effects) {
    SSAValue value = access.*field;
    if (!value || value.isMemory() || value.getStorage().getName() != name)
      continue;
    if (result && result != value)
      throw nb::value_error(("multiple versions of " + name).str().c_str());
    result = value;
  }
  if (!result)
    throw nb::key_error(name.str().c_str());
  return result.getImpl();
}

static std::string assembly(Program &program, bool generic) {
  OpPrintingFlags flags;
  flags.assumeVerified()
      .printPretty()
      .printGenericOpForm(generic)
      .enableDebugInfo(generic);
  std::string text;
  llvm::raw_string_ostream os(text);
  for (auto *op : program.instructions) {
    op->print(os, flags);
    os << '\n';
  }
  return text;
}
} // namespace

NB_MODULE(_bir, m) {
  m.doc() =
      "Read-only views of BIR expressions and their storage dependencies.";
  nb::class_<DialectRegistry>(m, "DialectRegistry");
  m.def(
      "x86_64",
      [] {
        DialectRegistry registry;
        registry.addArchitecture<X86>(x86::Mode::Long64, x86::Features{},
                                      x86::ABI::SysV);
        return registry;
      },
      "Configure the System V AMD64 calling convention.");
  m.def(
      "riscv",
      [](const std::string &isa, bool abiNames) {
        BIRContext context;
        std::string message;
        ScopedDiagnosticHandler handler(
            &context, [&](Diagnostic &diag) { message += diag.str(); });
        auto parsed = riscv::ISA::parse(UnknownLoc::get(&context), isa);
        if (failed(parsed))
          throw nb::value_error(message.c_str());
        DialectRegistry registry;
        riscv::Features features;
        features.abiNames = abiNames;
        registry.addArchitecture<RISCV>(std::move(*parsed), features);
        return registry;
      },
      "isa"_a = "rv64i", "abi_names"_a = true);

  m.def("parse", parse, "text"_a, "registry"_a = DialectRegistry(),
        "labels"_a = Labels{});
  m.def("lift", lift, "code"_a, "registry"_a, "address"_a = 0,
        "labels"_a = Labels{});
  nb::class_<Program>(m, "Program")
      .def(
          "__getitem__",
          [](Program &p, const std::string &name) {
            if (Instruction *op = p.labels.lookup(name))
              return op;
            throw nb::key_error(name.c_str());
          },
          nb::rv_policy::reference_internal)
      .def_prop_ro("mil", [](Program &p) { return &*p.mil; })
      .def_prop_ro("loops", [](Program &p) { return borrow(p, *p.loops); })
      .def("assembly", assembly, "generic"_a = false)
      .def_prop_ro("instructions",
                   [](Program &p) { return borrow(p, p.instructions); })
      .def_prop_ro("blocks", [](Program &p) {
        return borrow(
            p, llvm::map_range(*p.graph, [](CFGBlock &b) { return &b; }));
      });

  nb::class_<CFGLoop>(m, "Loop")
      .def_prop_ro("header", [](CFGLoop &loop) { return loop.getHeader(); })
      .def_prop_ro("depth", [](CFGLoop &loop) { return loop.getLoopDepth(); })
      .def_prop_ro("blocks", [](CFGLoop &loop) {
        return borrow(loop, loop.getBlocks());
      });

  nb::class_<MILInfo>(m, "MIL")
      .def_prop_ro("stack", &MILInfo::getStack)
      .def_prop_ro("variables", [](MILInfo &mil) {
        return borrow(mil,
                      llvm::map_range(mil.getVariables(),
                                      [](const Variable &v) { return &v; }));
      });
  nb::class_<Variable>(m, "Variable")
      .def_prop_ro(
          "is_argument",
          [](const Variable &v) { return v.kind == Variable::Argument; })
      .def_ro("number", &Variable::number)
      .def_prop_ro("definition",
                   [](const Variable &v) { return v.definition.getImpl(); })
      .def_prop_ro("expression",
                   [](const Variable &v) { return v.expression.getImpl(); });
  nb::class_<StackAnalysis>(m, "Stack")
      .def_prop_ro("objects", [](StackAnalysis &stack) {
        return borrow(stack,
                      llvm::map_range(stack.getObjects(),
                                      [](const StackObject &v) { return &v; }));
      });
  nb::class_<StackObject>(m, "StackObject")
      .def_ro("offset", &StackObject::offset)
      .def_ro("size", &StackObject::size)
      .def_ro("overlaps", &StackObject::overlaps)
      .def_prop_ro("type",
                   [](const StackObject &v) { return v.type.getImpl(); });

  nb::class_<CFGBlock>(m, "Block")
      .def_prop_ro("instructions",
                   [](CFGBlock &b) { return borrow(b, b.getInstructions()); })
      .def_prop_ro("successors",
                   [](CFGBlock &b) { return borrow(b, b.getSuccessors()); })
      .def_prop_ro("predecessors",
                   [](CFGBlock &b) { return borrow(b, b.getPredecessors()); })
      .def_prop_ro("arguments",
                   [](CFGBlock &b) { return values(b, b.getArguments()); });

  nb::class_<Instruction>(m, "Instruction")
      .def_prop_ro(
          "name",
          [](Instruction &op) { return op.getName().getStringRef().str(); })
      .def_prop_ro("address",
                   [](Instruction &op) -> std::optional<uint64_t> {
                     if (auto loc = dyn_cast<ByteRangeLoc>(op.getLoc()))
                       return loc.getOffset();
                     return std::nullopt;
                   })
      .def_prop_ro("operands",
                   [](Instruction &op) { return values(op, op.getOperands()); })
      .def_prop_ro("results",
                   [](Instruction &op) { return values(op, op.getResults()); })
      .def_prop_ro(
          "ssa",
          [](Instruction &op) -> std::optional<SSAView> {
            if (auto view = op.getSSA())
              return view;
            return std::nullopt;
          },
          nb::keep_alive<0, 1>());

  using ValueImpl = bir::detail::ValueImpl;
  nb::class_<ValueImpl>(m, "Value")
      .def_prop_ro("name",
                   [](ValueImpl &v) { return Value(&v).getName().str(); })
      .def_prop_ro("type", [](ValueImpl &v) { return v.getType().getImpl(); })
      .def_prop_ro("owner", [](ValueImpl &v) { return Value(&v).getOwner(); })
      .def_prop_ro("storage", [](ValueImpl &v) {
        return Value(&v).getStorage().getImpl();
      });

  nb::class_<TypeStorage>(m, "Type").def("__str__", [](TypeStorage &storage) {
    std::string text;
    llvm::raw_string_ostream os(text);
    Type(&storage).print(os);
    return text;
  });

  nb::class_<SSAView>(m, "SSAView")
      .def(
          "read",
          [](SSAView &view, const std::string &name) {
            return lookupAccess(view, name, &SSAAccess::input);
          },
          nb::rv_policy::reference_internal)
      .def(
          "write",
          [](SSAView &view, const std::string &name) {
            return lookupAccess(view, name, &SSAAccess::output);
          },
          nb::rv_policy::reference_internal)
      .def_prop_ro("il", &SSAView::getIL)
      .def_prop_ro("statement", &SSAView::getStatement)
      .def_prop_ro("block", &SSAView::getBlock)
      .def_prop_ro(
          "operands",
          [](SSAView &view) { return values(view, view.getOperands()); })
      .def_prop_ro(
          "results",
          [](SSAView &view) { return values(view, view.getResults()); })
      .def(
          "reaching_definitions",
          [](SSAView &view, unsigned index) {
            if (index >= view.getNumOperands())
              throw nb::index_error();
            return values(view, view.getInfo().getReachingDefinitions(
                                    view.getOperand(index)));
          },
          "operand"_a);

  using Definition = SSAValue::Impl;
  nb::class_<Definition>(m, "SSAValue")
      .def_prop_ro(
          "storage",
          [](Definition &v) { return SSAValue(&v).getStorage().getImpl(); })
      .def_prop_ro(
          "type",
          [](Definition &v) { return SSAValue(&v).getType().getImpl(); })
      .def_prop_ro("owner",
                   [](Definition &v) { return SSAValue(&v).getOwner(); })
      .def_prop_ro(
          "users",
          [](Definition &v) { return borrow(v, SSAValue(&v).getUsers()); })
      .def_prop_ro("is_live_in",
                   [](Definition &v) { return SSAValue(&v).isLiveIn(); })
      .def_prop_ro(
          "is_block_argument",
          [](Definition &v) { return isa<SSABlockArgument>(SSAValue(&v)); })
      .def_prop_ro("is_clobber",
                   [](Definition &v) { return SSAValue(&v).isClobber(); });
}
