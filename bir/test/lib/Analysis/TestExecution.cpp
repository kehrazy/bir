//===- TestExecution.cpp - Replay function executions --------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Analysis/MIL.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/IR/BuiltinOps.h"
#include "bir/Interfaces/DataFlowInterfaces.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"

using namespace bir;

namespace {
/// The LP64 test ABI in Analysis/Functions/Inputs/reference.py. Arguments
/// come from MIL. The first live-out holds the result, the rest must be
/// preserved across the call. Each case starts with fresh, private memory.
constexpr uint64_t dataBase = 0x4000;
constexpr uint64_t stackBase = 0x9000;

struct TestCase {
  std::vector<uint64_t> args, memory;
  uint64_t result;
  std::optional<std::vector<uint64_t>> after;
};

bool fromJSON(const llvm::json::Value &value, TestCase &test,
              llvm::json::Path path) {
  llvm::json::ObjectMapper map(value, path);
  return map && map.map("args", test.args) && map.map("memory", test.memory) &&
         map.map("result", test.result) && map.map("after", test.after);
}

/// Interpret integer expressions at their original evaluation sites. Scalar
/// reads follow SSA operands, including loop-carried block arguments. Memory
/// is mutable, so each access must consume its current dynamic version.
class Execution {
public:
  Execution(const MILInfo &mil, ArrayRef<Value> liveOuts, const TestCase &test)
      : mil(mil), ssa(mil.getSSA()), liveOuts(liveOuts), test(test) {}
  LogicalResult run(Location loc);

private:
  LogicalResult evaluate(Instruction *op);
  LogicalResult finish(Instruction *op);
  LogicalResult read(Instruction *op, Value source);
  LogicalResult write(Instruction *op, Value dest, Value value,
                      ArrayRef<SSAAccess> &writes);
  void store(uint64_t address, const APInt &bits);
  std::optional<APInt> load(uint64_t address, unsigned width) const;

  const MILInfo &mil;
  const SSAInfo &ssa;
  ArrayRef<Value> liveOuts;
  const TestCase &test;
  llvm::DenseMap<Value, APInt> values;
  llvm::DenseMap<SSAValue, APInt> definitions;
  llvm::DenseMap<uint64_t, uint8_t> bytes;
  uint64_t version = 0;
};

void Execution::store(uint64_t address, const APInt &bits) {
  for (unsigned i = 0; i < bits.getBitWidth() / 8; ++i)
    bytes[address + i] = bits.extractBitsAsZExtValue(8, i * 8);
}

std::optional<APInt> Execution::load(uint64_t address, unsigned width) const {
  APInt bits(width, 0);
  for (unsigned i = 0; i < width / 8; ++i) {
    auto it = bytes.find(address + i);
    if (it == bytes.end())
      return std::nullopt;
    bits.insertBits(it->second, i * 8, 8);
  }
  return bits;
}

LogicalResult Execution::read(Instruction *op, Value source) {
  Value result = op->getResult(0);
  if (!source.getOwner()) {
    auto it = definitions.find(op->getSSA().getRead(source));
    if (it == definitions.end())
      return op->emitOpError("missing input for ") << source.getName();
    values[result] = it->second;
    return success();
  }
  unsigned width = cast<IntegerType>(result.getType()).getWidth();
  if (width % 8)
    return op->emitOpError("expected a whole-byte read");
  uint64_t address = values.at(source).getZExtValue();
  auto bits = load(address, width);
  if (!bits)
    return op->emitOpError("uninitialized read at ") << address;
  values[result] = *bits;
  return success();
}

LogicalResult Execution::write(Instruction *op, Value dest, Value value,
                               ArrayRef<SSAAccess> &writes) {
  if (writes.empty() ||
      writes.front().access.getKind() != StorageAccess::Write ||
      writes.front().access.getReference() != dest)
    return op->emitOpError("missing destination write");
  SSAValue result = writes.front().output;
  writes = writes.drop_front();
  if (!values.contains(value))
    return op->emitOpError("missing store source");
  const APInt &bits = values.at(value);
  if (!dest.getOwner()) {
    definitions[result] = bits;
    while (!writes.empty()) {
      const auto &write = writes.front();
      const auto *alias = write.access.getAlias();
      if (!alias)
        break;
      if (alias->source != dest)
        return op->emitOpError("wrong alias source");
      APInt updated(cast<IntegerType>(write.output.getType()).getWidth(), 0);
      if (write.input) {
        auto it = definitions.find(write.input);
        if (it == definitions.end())
          return op->emitOpError("missing preserved bits for ")
                 << write.input.getStorage().getName();
        updated = it->second;
      }
      updated.insertBits(bits.extractBits(alias->width, alias->sourceOffset),
                         alias->destinationOffset);
      definitions[write.output] = std::move(updated);
      writes = writes.drop_front();
    }
    return success();
  }
  uint64_t address = values.at(dest).getZExtValue();
  unsigned size = bits.getBitWidth() / 8;
  auto contains = [&](uint64_t base, uint64_t length) {
    return size <= length && address - base <= length - size;
  };
  if (bits.getBitWidth() % 8 || (!contains(dataBase, test.memory.size() * 8) &&
                                 !contains(stackBase - 4096, 4096)))
    return op->emitOpError("invalid write at ") << address;
  store(address, bits);
  definitions[result] = APInt(64, ++version);
  return success();
}

LogicalResult Execution::evaluate(Instruction *op) {
  SSAView view = op->getSSA();
  if (!view)
    return op->emitOpError("ambiguous evaluation site");
  for (auto &effect : view.getAccesses()) {
    if (effect.access.getKind() == StorageAccess::Unknown)
      return op->emitOpError("cannot execute an unknown effect");
    if (!effect.input || !effect.input.isMemory())
      continue;
    auto it = definitions.find(effect.input);
    if (it == definitions.end() || it->second != version)
      return op->emitOpError("stale memory version");
    if (const auto *local = mil.getLocal(effect.access.getReference())) {
      auto ref = values.find(effect.access.getReference());
      if (ref == values.end() ||
          ref->second != stackBase + local->object->offset)
        return op->emitOpError("incorrect recovered stack address");
    }
  }

  for (Value input : op->getOperands())
    if (input.getOwner() && !values.contains(input))
      return op->emitOpError("missing operand value");
  if (auto ref = dyn_cast<MemoryReferenceOpInterface>(op)) {
    auto address = values.find(ref.getAddress());
    if (address == values.end() || address->second.getBitWidth() > 64)
      return op->emitOpError("expected an integer address of at most 64 bits");
    values[op->getResult(0)] = APInt(address->second);
    return success();
  }
  for (Value result : op->getResults())
    if (!isa<IntegerType>(result.getType()))
      return op->emitOpError("expected scalar integer results");
  if (auto load = dyn_cast<LoadOpInterface>(op))
    return read(op, load.getSource());
  auto writes = view.getAccesses();
  if (auto store = dyn_cast<StoreOpInterface>(op))
    return write(op, store.getDestination(), store.getSource(), writes);
  if (auto parallel = dyn_cast<ParallelStore>(op)) {
    for (auto [dest, source] :
         llvm::zip_equal(parallel.getDestinations(), parallel.getSources()))
      if (failed(write(op, dest, source, writes)))
        return failure();
    return success();
  }
  if (isa<Jump, Return, scf::ExecuteRegion, scf::Yield>(op) &&
      !op->getNumResults())
    return success();

  // Only implement the scalar builtins exercised by the fixtures. Reject
  // everything else, including any unmodeled architecture-specific operation.
  if (auto constant = dyn_cast<Constant>(op)) {
    values[constant.getResult()] =
        cast<IntegerAttr>(constant.getValue()).getValue();
    return success();
  }
  for (Value input : op->getOperands())
    if (!values.contains(input))
      return op->emitOpError("expected an explicit load");
  if (isa<scf::If>(op) && !op->getNumResults())
    return success();
  if (auto ext = dyn_cast<ZExt>(op)) {
    auto type = cast<IntegerType>(ext.getResult().getType());
    values[ext.getResult()] = values.at(ext.getInput()).zext(type.getWidth());
    return success();
  }
  if (auto mul = dyn_cast<MulSIExtended>(op)) {
    const APInt &lhs = values.at(mul.getLhs());
    const APInt &rhs = values.at(mul.getRhs());
    unsigned width = lhs.getBitWidth();
    APInt product = lhs.sext(2 * width) * rhs.sext(2 * width);
    values[mul.getLow()] = product.trunc(width);
    values[mul.getHigh()] = product.extractBits(width, width);
    return success();
  }
  if (op->getNumOperands() != 2 || op->getNumResults() != 1)
    return op->emitOpError("unsupported operation in execution test");
  const auto &lhs = values.at(op->getOperand(0));
  const auto &rhs = values.at(op->getOperand(1));
  auto result = llvm::TypeSwitch<Instruction *, std::optional<APInt>>(op)
                    .Case<Add>([&](Add add) {
                      if (add.getSsat())
                        return lhs.sadd_sat(rhs);
                      if (add.getUsat())
                        return lhs.uadd_sat(rhs);
                      return lhs + rhs;
                    })
                    .Case<Sub>([&](Sub sub) {
                      if (sub.getSsat())
                        return lhs.ssub_sat(rhs);
                      if (sub.getUsat())
                        return lhs.usub_sat(rhs);
                      return lhs - rhs;
                    })
                    .Case<Mul>([&](auto) { return lhs * rhs; })
                    .Case<And>([&](auto) { return lhs & rhs; })
                    .Case<Xor>([&](auto) { return lhs ^ rhs; })
                    .Case<Shl>([&](auto) { return lhs.shl(rhs); })
                    .Case<LShr>([&](auto) { return lhs.lshr(rhs); })
                    .Case<Eq>([&](auto) { return APInt(1, lhs == rhs); })
                    .Case<ULt>([&](auto) { return APInt(1, lhs.ult(rhs)); })
                    .Default(std::nullopt);
  if (!result)
    return op->emitOpError("unsupported operation in execution test");
  values[op->getResult(0)] = std::move(*result);
  return success();
}

LogicalResult Execution::finish(Instruction *op) {
  for (auto [i, key] : llvm::enumerate(liveOuts)) {
    auto it = definitions.find(op->getSSA().getRead(key));
    if (it == definitions.end())
      return op->emitOpError("missing live-out ") << key.getName();
    uint64_t expected =
        i ? definitions.at(ssa.getLiveIn(key)).getZExtValue() : test.result;
    if (it->second != expected)
      return op->emitOpError("expected ")
             << key.getName() << " = " << expected << ", got "
             << it->second.getZExtValue();
  }
  for (auto [i, word] :
       llvm::enumerate(test.after ? *test.after : test.memory)) {
    auto actual = load(dataBase + 8 * i, 64);
    if (!actual || *actual != word)
      return op->emitOpError("wrong memory at word ")
             << i << ", expected " << word;
  }
  return success();
}

LogicalResult Execution::run(Location loc) {
  if (test.after && test.after->size() != test.memory.size())
    return emitError(loc, "inconsistent test buffer sizes");
  for (auto [i, word] : llvm::enumerate(test.memory))
    store(dataBase + i * 8, APInt(64, word));
  if (auto memory = ssa.getLiveIn({}))
    definitions[memory] = APInt(64, 0);
  for (auto &var : mil.getVariables()) {
    if (var.kind != Variable::Argument)
      continue;
    if (var.number >= test.args.size())
      return emitError(loc) << "unexpected argument " << var.number;
    auto type = dyn_cast<IntegerType>(var.definition.getType());
    if (!type)
      return emitError(loc, "expected an integer argument");
    definitions[var.definition] = APInt(type.getWidth(), test.args[var.number]);
  }
  if (auto *stack = mil.getStack())
    if (auto sp = ssa.getLiveIn(stack->getStackPointer()))
      definitions[sp] = APInt(64, stackBase);
  // Match the stack, saved frame and return address used by reference.py.
  for (auto [i, key] : llvm::enumerate(liveOuts)) {
    auto type = dyn_cast<IntegerType>(key.getType());
    if (!type || type.getWidth() != 64 || !ssa.getLiveIn(key))
      return emitError(loc) << "expected a 64-bit live-out " << key.getName();
    if (i)
      definitions.try_emplace(ssa.getLiveIn(key), 64, stackBase + i * 0x1000);
  }

  CFGBlock *pred = nullptr, *block = &ssa.getGraph().front();
  for (unsigned step = 0; step < 10000; ++step) {
    // All incoming values are read before any block argument is overwritten.
    SmallVector<APInt> incoming;
    for (auto def : ssa.getSuccessorOperands(pred, block)) {
      auto it = definitions.find(def);
      if (it == definitions.end())
        return emitError(loc) << "undefined edge operand entering block "
                              << block->getNumber();
      incoming.push_back(it->second);
    }
    for (auto [arg, value] : llvm::zip_equal(block->getArguments(), incoming))
      definitions[arg] = std::move(value);

    unsigned index = 0;
    for (auto *statement : block->getInstructions()) {
      for (auto *op : ssa.getStorage().getExpressions(statement))
        if (failed(evaluate(op)))
          return failure();
      if (isa<Return>(statement))
        return finish(statement);
      if (auto branch = dyn_cast<scf::If>(statement)) {
        if (block->getSuccessors().size() != 2)
          return statement->emitOpError("expected two successors");
        index = values.at(branch.getCondition()).isZero();
      }
    }
    if (block->hasUnknownSuccessor() || block->getExternalTarget() ||
        index >= block->getSuccessors().size())
      return emitError(loc)
             << "missing local successor of block " << block->getNumber();
    pred = block;
    block = block->getSuccessors()[index];
  }
  return emitError(loc, "function did not return within 10000 blocks");
}
} // namespace

namespace test {
LogicalResult checkExecution(const MILInfo &mil, ArrayRef<Value> liveOuts,
                             StringRef path, Location loc) {
  if (mil.getSSA().getGraph().empty() || liveOuts.empty())
    return emitError(loc, "execution requires a function and --live-out");
  auto input = llvm::MemoryBuffer::getFile(path);
  if (!input)
    return emitError(loc) << path << ": " << input.getError().message();
  auto cases = llvm::json::parse<std::vector<TestCase>>((*input)->getBuffer());
  if (!cases)
    return emitError(loc) << path << ": " << llvm::toString(cases.takeError());
  if (cases->empty())
    return emitError(loc) << path << ": no execution cases";
  for (auto [i, test] : llvm::enumerate(*cases))
    if (failed(Execution(mil, liveOuts, test).run(loc)))
      return emitError(loc) << path << ": execution case " << i << " failed";
  return success();
}
} // namespace test
