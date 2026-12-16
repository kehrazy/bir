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
#include "bir/IR/BuiltinOps.h"
#include "bir/IR/Verifier.h"
#include "bir/InitAllDialects.h"
#include "bir/Interfaces/FlagInterfaces.h"
#include "bir/Parser/Parser.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
#include <nanobind/nanobind.h>
#include <nanobind/stl/map.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/unique_ptr.h>
#include <nanobind/stl/vector.h>

using namespace bir;
namespace nb = nanobind;
using namespace nb::literals;

#ifdef BIR_INCLUDE_TESTS
namespace test {
void registerTestDialect(DialectRegistry &);
LogicalResult checkDataFlow(const SSAInfo &);
LogicalResult checkExecution(const MILInfo &, ArrayRef<Value>, StringRef,
                             Location);
} // namespace test
#endif

namespace {
/// The context owns all expressions. Destroy the attached views before
/// releasing the block and its context, including on a failed import.
struct Program {
  DialectRegistry registry;
  BIRContext context;
  Block block;
  SmallVector<Instruction *> instructions;
  llvm::StringMap<Instruction *> labels;
  std::vector<std::string> mnemonics;
  SmallVector<Value> liveOuts;
  std::optional<ControlFlowGraph> graph;
  std::optional<DominatorTree> tree;
  std::optional<CFGLoopInfo> loops;
  std::optional<SSAInfo> ssa;
  std::optional<MILInfo> mil;

  void analyze(Architecture *arch, ArrayRef<std::string> outputs = {},
               ArrayRef<std::string> arguments = {}) {
    auto resolve = [&](ArrayRef<std::string> names) {
      SmallVector<Value> inputs;
      for (const auto &name : names) {
        Value input = arch->lookupInput(name);
        if (!input || input.getOwner() || llvm::is_contained(inputs, input))
          throw nb::value_error(("invalid or duplicate input " + name).c_str());
        inputs.push_back(input);
      }
      return inputs;
    };
    liveOuts = resolve(outputs);
    graph.emplace(instructions);
    tree.emplace(*graph);
    loops.emplace(*tree);
    ssa.emplace(*graph, *tree, arch ? arch->getAsObject() : Object(), liveOuts);
    mil.emplace(*ssa, resolve(arguments));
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
  return borrow(owner, llvm::map_range(range, [](auto v) {
                  if constexpr (std::is_base_of_v<Value, decltype(v)>)
                    return Value(v).getImpl();
                  else
                    return v.getImpl();
                }));
}

using Labels = std::map<std::string, uint64_t>;

static std::unique_ptr<Program>
parse(const std::string &text, DialectRegistry registry, const Labels &labels) {
  auto program = std::make_unique<Program>();
  program->registry = registry;
  registerAllDialects(registry);
#ifdef BIR_INCLUDE_TESTS
  test::registerTestDialect(registry);
#endif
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

static std::unique_ptr<Program>
lift(nb::bytes code, const DialectRegistry &registry, uint64_t address,
     const Labels &labels, const std::vector<std::string> &liveOuts,
     const std::vector<std::string> &arguments) {
  auto program = std::make_unique<Program>();
  program->registry = registry;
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
  std::optional<uint64_t> offset, length;
  ScopedDiagnosticHandler handler(&context, [&](Diagnostic &diag) {
    if (auto loc = dyn_cast<ByteRangeLoc>(diag.getLocation()); loc && !offset) {
      offset = loc.getOffset();
      length = loc.getLength();
    }
    message += diag.str() + "\n";
  });
  OpBuilder builder(&context);
  auto emit = [&](Instruction *op, StringRef mnemonic, StringRef) {
    if (failed(verify(op)))
      return failure();
    program->instructions.push_back(op);
    program->mnemonics.push_back(mnemonic.str());
    return success();
  };
  auto bytes = ArrayRef(static_cast<const uint8_t *>(code.data()), code.size());
  if (failed(lifter.lift(bytes, address, builder, emit))) {
    nb::object kind = nb::module_::import_("bir").attr("LiftError");
    nb::object error = kind(message);
    error.attr("offset") = nb::cast(offset);
    error.attr("length") = nb::cast(length);
    PyErr_SetObject(kind.ptr(), error.ptr());
    throw nb::python_error();
  }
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
  program->analyze(arch, liveOuts, arguments);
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

template <typename View>
static std::string printView(const View &view) {
  std::string text;
  llvm::raw_string_ostream os(text);
  view.print(os);
  return text;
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

/// Use the same verifier as bir-opt while preserving the original graph.
/// Decode-dependent input resolution must use the original architecture.
static std::string roundtrip(Program &program, bool generic) {
  BIRContext context;
  auto registry = program.registry;
  registerAllDialects(registry);
#ifdef BIR_INCLUDE_TESTS
  test::registerTestDialect(registry);
#endif
  FallbackAsmResourceMap resources;
  ParserConfig config(&context, registry, &resources);
  std::string message;
  ScopedDiagnosticHandler handler(
      &context, [&](Diagnostic &diag) { message += diag.str() + "\n"; });
  Block block;
  std::string text;
  llvm::raw_string_ostream os(text);
  if (failed(parseSourceString(assembly(program, generic), &block, config)) ||
      failed(verifyAssemblyRoundtrip(block, os, false, config, resources)))
    throw nb::value_error(message.c_str());
  return text;
}

/// Visit each operation once, even when an expression is shared across
/// operand slots or is also a statement in a nested region.
template <typename Owner>
static nb::list walk(Owner &owner, ArrayRef<Instruction *> roots,
                     nb::args names) {
  SmallVector<std::string> filter;
  for (auto name : names)
    filter.push_back(nb::cast<std::string>(name));
  SmallVector<Instruction *> result;
  llvm::SmallPtrSet<Instruction *, 32> seen;
  auto visit = [&](auto &&self, Instruction *op) -> void {
    if (!op || !seen.insert(op).second)
      return;
    if (filter.empty() ||
        llvm::is_contained(filter, op->getName().getStringRef()))
      result.push_back(op);
    for (Value operand : op->getOperands())
      self(self, operand.getOwner());
    for (Region &region : op->getRegions())
      for (Block &block : region)
        for (auto &child : block)
          if (child.use_empty())
            self(self, &child);
  };
  for (auto *root : roots)
    visit(visit, root);
  return borrow(owner, result);
}

/// Python integers can represent the complete bit pattern of wide literals.
static nb::object getLiteral(Instruction &op) {
  auto constant = dyn_cast<Constant>(&op);
  if (!constant)
    return nb::none();
  auto value = constant.getValue();
  if (auto integer = dyn_cast<IntegerAttr>(value)) {
    llvm::SmallString<32> digits;
    integer.getValue().toString(digits, 10, true);
    return nb::steal<nb::object>(
        PyLong_FromString(digits.c_str(), nullptr, 10));
  }
  // Preserve extended precision and NaN payloads.
  return nb::cast(printView(value));
}

static nb::set flags(Instruction &op,
                     ArrayRef<Attribute> (FlagsInterface::*get)()) {
  nb::set result;
  if (auto interface = dyn_cast<FlagsInterface>(&op))
    for (Attribute flag : (interface.*get)())
      result.add(printView(flag));
  return result;
}

static nb::list accesses(nb::object parent, ArrayRef<SSAAccess> effects) {
  nb::list result;
  for (const SSAAccess &effect : effects)
    result.append(nb::cast(&effect, nb::rv_policy::reference_internal, parent));
  return result;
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
  nb::enum_<x86::Mode>(m, "X86Mode")
      .value("real16", x86::Mode::Real16)
      .value("real32", x86::Mode::Real32)
      .value("legacy16", x86::Mode::Legacy16)
      .value("legacy32", x86::Mode::Legacy32)
      .value("compat16", x86::Mode::Compat16)
      .value("compat32", x86::Mode::Compat32)
      .value("long64", x86::Mode::Long64);
  nb::enum_<x86::ABI>(m, "X86ABI")
      .value("unknown", x86::ABI::Unknown)
      .value("sysv", x86::ABI::SysV)
      .value("win64", x86::ABI::Win64);
  m.def(
      "x86",
      [](x86::Mode mode, x86::ABI abi, bool microcodeUpdate) {
        if (abi != x86::ABI::Unknown && mode != x86::Mode::Long64)
          throw nb::value_error("X86 ABI requires 64-bit mode");
        DialectRegistry registry;
        x86::Features features;
        features.microcodeUpdate = microcodeUpdate;
        registry.addArchitecture<X86>(mode, features, abi);
        return registry;
      },
      "mode"_a = x86::Mode::Long64, "abi"_a = x86::ABI::Unknown,
      "microcode_update"_a = true);
  m.def(
      "riscv",
      [](const std::string &isa, bool abiNames, unsigned vlen,
         bool experimental) {
        BIRContext context;
        std::string message;
        ScopedDiagnosticHandler handler(
            &context, [&](Diagnostic &diag) { message += diag.str(); });
        auto parsed =
            riscv::ISA::parse(UnknownLoc::get(&context), isa, experimental);
        if (failed(parsed))
          throw nb::value_error(message.c_str());
        DialectRegistry registry;
        riscv::Features features;
        features.abiNames = abiNames;
        if (vlen && (!parsed->getMinVLen() || !llvm::isPowerOf2_32(vlen) ||
                     vlen < parsed->getMinVLen() || vlen > 65536))
          throw nb::value_error("invalid VLEN for this ISA");
        features.vlen = vlen;
        registry.addArchitecture<RISCV>(std::move(*parsed), features);
        return registry;
      },
      "isa"_a = "rv64i", "abi_names"_a = true, "vlen"_a = 0,
      "experimental"_a = false);

  m.def("parse", parse, "text"_a, "registry"_a = DialectRegistry(),
        "labels"_a = Labels{});
  m.def("lift", lift, "code"_a, "registry"_a, "address"_a = 0,
        "labels"_a = Labels{}, "live_outs"_a = std::vector<std::string>{},
        "arguments"_a = std::vector<std::string>{});
  nb::class_<Program>(m, "Program")
      .def(
          "__getitem__",
          [](Program &p, const std::string &name) {
            if (Instruction *op = p.labels.lookup(name))
              return op;
            throw nb::key_error(name.c_str());
          },
          nb::rv_policy::reference_internal)
      .def(
          "immediate_dominator",
          [](Program &p, CFGBlock &block) -> CFGBlock * {
            auto *node = p.tree->getNode(&block);
            return node && node->getIDom() ? node->getIDom()->getBlock()
                                           : nullptr;
          },
          nb::rv_policy::reference_internal)
      .def(
          "loop_for",
          [](Program &p, CFGBlock &block) {
            return p.loops->getLoopFor(&block);
          },
          nb::rv_policy::reference_internal)
      .def("walk",
           [](Program &p, nb::args names) {
             return walk(p, p.instructions, names);
           })
      .def("roundtrip", roundtrip, "generic"_a = false)
      .def_prop_ro(
          "definitions",
          [](Program &p) { return values(p, p.ssa->getDefinitions()); })
      .def(
          "edge_operands",
          [](Program &p, CFGBlock *from, CFGBlock *to) {
            return values(p, p.ssa->getSuccessorOperands(from, to));
          },
          "pred"_a.none(), "succ"_a)
      .def_ro("mnemonics", &Program::mnemonics)
      .def("ssa_text", [](Program &p) { return printView(*p.ssa); })
      .def("mil_text", [](Program &p) { return printView(*p.mil); })
      .def("types_text",
           [](Program &p) { return printView(p.mil->getTypes()); })
      .def("stack_text",
           [](Program &p) {
             if (auto *stack = p.mil->getStack())
               return printView(*stack);
             throw nb::value_error("architecture has no stack model");
           })
#ifdef BIR_INCLUDE_TESTS
      .def("check_data_flow",
           [](Program &p) {
             if (failed(test::checkDataFlow(*p.ssa)))
               throw nb::value_error("SSA disagrees with backwards CFG search");
           })
      .def("check_execution",
           [](Program &p, const std::string &path) {
             if (failed(test::checkExecution(*p.mil, p.liveOuts, path,
                                             UnknownLoc::get(&p.context))))
               throw nb::value_error("MIL disagrees with reference execution");
           })
#endif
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
      .def("web", [](MILInfo &mil,
                     SSAValue::Impl &v) { return values(mil, mil.getWeb(&v)); })
      .def("roles",
           [](MILInfo &mil, SSAValue::Impl &v) {
             InferredType type = mil.getTypes().getType(SSAValue(&v));
             nb::set roles;
             if (type.hasRole(InferredType::Address))
               roles.add("address");
             if (type.hasRole(InferredType::Signed))
               roles.add("signed");
             if (type.hasRole(InferredType::Unsigned))
               roles.add("unsigned");
             return roles;
           })
      .def_prop_ro("variables", [](MILInfo &mil) {
        return borrow(mil,
                      llvm::map_range(mil.getVariables(),
                                      [](const Variable &v) { return &v; }));
      });
  nb::class_<Variable>(m, "Variable")
      .def_prop_ro(
          "is_argument",
          [](const Variable &v) { return v.kind == Variable::Argument; })
      .def_prop_ro("is_local",
                   [](const Variable &v) { return v.kind == Variable::Local; })
      .def_prop_ro(
          "is_temporary",
          [](const Variable &v) { return v.kind == Variable::Temporary; })
      .def_ro("object", &Variable::object)
      .def_ro("number", &Variable::number)
      .def_prop_ro("definition",
                   [](const Variable &v) { return v.definition.getImpl(); })
      .def_prop_ro("expression",
                   [](const Variable &v) { return v.expression.getImpl(); });
  nb::class_<StackAnalysis>(m, "Stack")
      .def("reaching_stores",
           [](StackAnalysis &stack, const SSAAccess &read) {
             return values(stack, stack.getReachingStores(read));
           })
      .def_prop_ro("objects", [](StackAnalysis &stack) {
        return borrow(stack,
                      llvm::map_range(stack.getObjects(),
                                      [](const StackObject &v) { return &v; }));
      });
  nb::class_<StackObject>(m, "StackObject")
      .def_prop_ro(
          "accesses",
          [](StackObject &object) { return borrow(object, object.accesses); })
      .def_ro("offset", &StackObject::offset)
      .def_ro("size", &StackObject::size)
      .def_ro("overlaps", &StackObject::overlaps)
      .def_prop_ro("type",
                   [](const StackObject &v) { return v.type.getImpl(); });

  nb::class_<SSAAccess>(m, "Access")
      .def_prop_ro("owner",
                   [](const SSAAccess &a) { return a.access.getOwner(); })
      .def_prop_ro("input",
                   [](const SSAAccess &a) { return a.input.getImpl(); })
      .def_prop_ro("output",
                   [](const SSAAccess &a) { return a.output.getImpl(); })
      .def_prop_ro("reference", [](const SSAAccess &a) {
        return a.access.getReference().getImpl();
      });

  nb::class_<CFGBlock>(m, "Block")
      .def_prop_ro("instructions",
                   [](CFGBlock &b) { return borrow(b, b.getInstructions()); })
      .def_prop_ro("successors",
                   [](CFGBlock &b) { return borrow(b, b.getSuccessors()); })
      .def_prop_ro("predecessors",
                   [](CFGBlock &b) { return borrow(b, b.getPredecessors()); })
      .def_prop_ro("unknown_successor", &CFGBlock::hasUnknownSuccessor)
      .def_prop_ro("external_target", &CFGBlock::getExternalTarget)
      .def_prop_ro("arguments",
                   [](CFGBlock &b) { return values(b, b.getArguments()); });

  nb::class_<Instruction>(m, "Instruction")
      .def("walk", [](Instruction &root,
                      nb::args names) { return walk(root, &root, names); })
      .def_prop_ro("read_flags",
                   [](Instruction &op) {
                     return flags(op, &FlagsInterface::getReadFlags);
                   })
      .def_prop_ro("written_flags",
                   [](Instruction &op) {
                     return flags(op, &FlagsInterface::getWrittenFlags);
                   })
      .def_prop_ro("undefined_flags",
                   [](Instruction &op) {
                     return flags(op, &FlagsInterface::getUndefinedFlags);
                   })
      .def_prop_ro("literal", getLiteral)
      .def_prop_ro(
          "name",
          [](Instruction &op) { return op.getName().getStringRef().str(); })
      .def_prop_ro("address",
                   [](Instruction &op) -> std::optional<uint64_t> {
                     if (auto loc = dyn_cast<ByteRangeLoc>(op.getLoc()))
                       return loc.getOffset();
                     return std::nullopt;
                   })
      .def_prop_ro("attributes",
                   [](Instruction &op) {
                     std::map<std::string, std::string> attributes;
                     for (auto attr : op.getAttrs())
                       attributes.emplace(attr.getName().getValue().str(),
                                          printView(attr.getValue()));
                     return attributes;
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
      .def_prop_ro("accesses",
                   [](SSAView &view) {
                     return accesses(
                         nb::find(&view),
                         view.getIL() == view.getStatement()
                             ? view.getInfo().getAccesses(view.getStatement())
                             : view.getAccesses());
                   })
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
      .def_prop_ro("is_memory",
                   [](Definition &v) { return SSAValue(&v).isMemory(); })
      .def_prop_ro("version",
                   [](Definition &v) { return SSAValue(&v).getVersion(); })
      .def_prop_ro(
          "stored_value",
          [](Definition &v) { return SSAValue(&v).getStoredValue().getImpl(); })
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
