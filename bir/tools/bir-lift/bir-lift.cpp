//===- bir-lift.cpp - Lift instruction streams to BIR ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/RISCVOptions.h"
#include "bir/Architecture/X86/X86.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/IR/Verifier.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;
namespace cl = llvm::cl;

namespace {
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
  for (size_t offset = 0; offset < bytes.size();) {
    auto inst = arch->decode(bytes.drop_front(offset), baseAddress + offset);
    if (failed(inst))
      return failure();
    auto root = lift(*inst, builder);
    if (failed(root) || failed(verify(*root)))
      return failure();
    if (showInst) {
      llvm::outs() << "// " << inst->getMnemonic();
      if constexpr (std::is_same_v<Arch, X86>)
        llvm::outs() << ' ' << inst->getIFormName();
      llvm::outs() << '\n';
    }
    (*root)->print(llvm::outs(), flags);
    llvm::outs() << '\n';
    offset += inst->loc.getLength();
  }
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
