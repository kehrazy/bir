//===- BirOptMain.cpp - BIR optimizer driver ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Tools/bir-opt/BirOptMain.h"
#include "bir/IR/Instruction.h"
#include "bir/Parser/Parser.h"
#include "bir/Tools/ArchitectureRegistry.h"
#include "mlir/Support/FileUtilities.h"
#include "mlir/Support/ToolUtilities.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/SourceMgrDiagnosticVerifier.h"
#include "llvm/Support/ToolOutputFile.h"

using namespace bir;
using llvm::SourceMgr;
namespace cl = llvm::cl;

namespace {
cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input .bir file>"), cl::init("-"));
cl::opt<std::string> outputFilename("o", cl::desc("Output filename"),
                                    cl::value_desc("filename"), cl::init("-"));
cl::opt<bool>
    printGeneric("bir-print-op-generic",
                 cl::desc("Print generic assembly with types and locations"));
cl::opt<bool> verifyRoundtrip(
    "verify-roundtrip",
    cl::desc("Reparse the output and compare the full typed IR"));
cl::opt<bool> verifyDiagnostics(
    "verify-diagnostics",
    cl::desc("Check emitted diagnostics against expected-* comments"));
cl::opt<bool> allowUnregistered("allow-unregistered-dialect",
                                cl::desc("Allow unregistered operations"));
cl::opt<std::string> splitInputFile(
    "split-input-file", cl::ValueOptional,
    cl::desc("Split input at the specified marker (default: // -----)"));
cl::opt<std::string> outputSplitMarker("output-split-marker",
                                       cl::desc("Separator for output chunks"),
                                       cl::init(mlir::kDefaultSplitMarker));
} // namespace

static SourceMgr::DiagKind getDiagKind(DiagnosticSeverity severity) {
  switch (severity) {
  case DiagnosticSeverity::Error:
    return SourceMgr::DK_Error;
  case DiagnosticSeverity::Warning:
    return SourceMgr::DK_Warning;
  case DiagnosticSeverity::Remark:
    return SourceMgr::DK_Remark;
  case DiagnosticSeverity::Note:
    return SourceMgr::DK_Note;
  }
  llvm_unreachable("unknown diagnostic severity");
}

static cl::list<BirOptPass> &getPassPipeline() {
  static cl::list<BirOptPass> passes(cl::desc("Passes to run"));
  return passes;
}

void bir::registerBirOptPass(StringRef argument, StringRef description,
                             BirOptPass pass) {
  getPassPipeline().getParser().addLiteralOption(argument, pass, description);
}

LogicalResult bir::BirOptMain(int argc, char **argv, StringRef toolName,
                              DialectRegistry &registry,
                              const ArchitectureRegistry &architectures) {
  llvm::InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, toolName);
  BIRContext driverContext;
  Location loc = UnknownLoc::get(&driverContext);
  if (splitInputFile.getNumOccurrences() && splitInputFile.empty())
    splitInputFile = mlir::kDefaultSplitMarker;
  if (!splitInputFile.empty() && splitInputFile.size() < 3)
    return emitError(loc, "split marker must have at least three characters");

  if (failed(architectures.addToRegistry(registry, loc)))
    return failure();

  std::string message;
  auto input = mlir::openInputFile(inputFilename, &message);
  if (!input)
    return emitError(loc, message);
  auto output = mlir::openOutputFile(outputFilename, &message);
  if (!output)
    return emitError(loc, message);

  auto processBuffer = [&](std::unique_ptr<llvm::MemoryBuffer> buffer,
                           raw_ostream &os) -> LogicalResult {
    SourceMgr mgr;
    const auto *source = buffer.get();
    mgr.AddNewSourceBuffer(std::move(buffer), llvm::SMLoc());
    BIRContext context;
    FallbackAsmResourceMap resources;
    ParserConfig config(&context, registry, &resources);
    config.allowUnregisteredDialects(allowUnregistered);

    using Verifier = llvm::SourceMgrDiagnosticVerifier;
    std::optional<Verifier> verifier;
    if (verifyDiagnostics)
      verifier.emplace();

    auto report = [&](Diagnostic &diag) {
      llvm::SMLoc loc;
      if (auto range = dyn_cast<ByteRangeLoc>(diag.getLocation()))
        if (range.getOffset() <= source->getBufferSize())
          loc = llvm::SMLoc::getFromPointer(source->getBufferStart() +
                                            range.getOffset());
      auto kind = getDiagKind(diag.getSeverity());
      if (!verifier)
        return mgr.PrintMessage(loc, kind, diag.str());
      auto [line, col] =
          loc.isValid() ? mgr.getLineAndColumn(loc) : std::make_pair(0u, 0u);
      auto result = verifier->process(llvm::errs(), mgr, kind, loc.isValid(),
                                      source, line, col, diag.str());
      if (result == Verifier::MatchResult::Unexpected)
        mgr.PrintMessage(loc, SourceMgr::DK_Error,
                         "unexpected " + Verifier::getDiagKindStr(kind) + ": " +
                             diag.str());
    };
    ScopedDiagnosticHandler handler(&context, [&](Diagnostic &diag) {
      report(diag);
      for (Diagnostic &note : diag.getNotes())
        report(note);
    });
    Block block;
    LogicalResult parsed = parseSourceFile(mgr, &block, config);
    if (succeeded(parsed))
      for (BirOptPass pass : getPassPipeline())
        if (failed(parsed = pass(block, config)))
          break;
    if (verifier)
      return success(verifier->verify(llvm::errs(), mgr));
    if (failed(parsed))
      return failure();
    if (!verifyRoundtrip) {
      printAssembly(block, os, printGeneric, config, resources);
      return success();
    }
    return verifyAssemblyRoundtrip(block, os, printGeneric, config, resources);
  };

  if (failed(mlir::splitAndProcessBuffer(std::move(input), processBuffer,
                                         output->os(), splitInputFile,
                                         outputSplitMarker)))
    return failure();
  output->keep();
  return success();
}
