//===- bir-lift.cpp - Lift instruction streams to BIR ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/X86/X86.h"
#include "bir/Architecture/X86/X86Options.h"
#include "bir/IR/Verifier.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "llvm/ADT/StringExtras.h"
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
static LogicalResult lift(X86 *arch, ArrayRef<uint8_t> bytes) {
  OpBuilder builder(arch->getContext());
  X86::InstructionStream stream(*arch);
  OpPrintingFlags flags;
  flags.assumeVerified()
      .printGenericOpForm(printGeneric)
      .enableDebugInfo(printGeneric);
  for (size_t offset = 0; offset < bytes.size();) {
    auto inst = arch->decode(bytes.drop_front(offset), baseAddress + offset);
    if (failed(inst))
      return failure();
    auto root = stream.lift(*inst, builder);
    if (failed(root) || failed(verify(*root)))
      return failure();
    if (showInst)
      llvm::outs() << "// " << inst->getMnemonic() << ' '
                   << inst->getIFormName() << '\n';
    (*root)->print(llvm::outs(), flags);
    llvm::outs() << '\n';
    offset += inst->loc.getLength();
  }
  return success();
}

int main(int argc, char **argv) {
  llvm::InitLLVM init(argc, argv);
  registerX86Architecture();
  ArchitectureCLParser architecture("", "Available architectures");
  cl::ParseCommandLineOptions(argc, argv, "BIR instruction lifter\n");
  BIRContext context;
  Location loc = UnknownLoc::get(&context);
  DialectRegistry registry;
  if (architecture.hasAnyOccurrences()) {
    if (failed(architecture.addToRegistry(registry, loc)))
      return 1;
  } else if (x86::getModeOption().getNumOccurrences()) {
    registry.addArchitecture<X86>(x86::getModeOption().getValue());
  } else {
    emitError(loc, "expected an architecture");
    return 1;
  }
  auto *arch = static_cast<X86 *>(registry.loadArchitecture(&context));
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
