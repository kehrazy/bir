//===- TestCodeCompletion.cpp - Assembly completion tests -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/AsmParser/AsmParser.h"
#include "bir/AsmParser/CodeComplete.h"
#include "bir/IR/Block.h"
#include "bir/IR/DialectRegistry.h"
#include "llvm/Support/SourceMgr.h"

using namespace bir;

namespace {
/// Anchor each completion on the enclosing test operation so that lit can
/// check its source location, including requests at the start of a buffer.
class TestCodeCompleteContext : public AsmParserCodeCompleteContext {
public:
  TestCodeCompleteContext(Instruction *op, SMLoc loc)
      : AsmParserCodeCompleteContext(loc), op(op) {}

  void completeDialectName(StringRef prefix) override {
    op->emitRemark() << "dialect '" << prefix << "'";
  }
  void completeOperationName(StringRef name) override {
    op->emitRemark() << "operation in '" << name << "'";
  }
  void appendBlockCompletion(StringRef name) override {
    op->emitRemark() << "block " << name;
  }
  void completeExpectedTokens(ArrayRef<StringRef> tokens,
                              bool optional) override {
    for (StringRef token : tokens)
      op->emitRemark() << (optional ? "optional " : "expected ") << token;
  }
  void completeAttribute(const llvm::StringMap<Attribute> &aliases) override {
    op->emitRemark("attribute");
    completeDialectAttributeOrAlias(aliases);
  }
  void completeType(const llvm::StringMap<Type> &aliases) override {
    op->emitRemark("type");
    completeDialectTypeOrAlias(aliases);
  }
  void completeDialectAttributeOrAlias(
      const llvm::StringMap<Attribute> &aliases) override {
    for (const auto &entry : aliases)
      op->emitRemark() << "attribute alias " << entry.getKey();
  }
  void
  completeDialectTypeOrAlias(const llvm::StringMap<Type> &aliases) override {
    for (const auto &entry : aliases)
      op->emitRemark() << "type alias " << entry.getKey();
  }

private:
  Instruction *op;
};
} // namespace

namespace test {
void registerTestDialect(DialectRegistry &registry);

LogicalResult checkCodeCompletion(Instruction *op, StringRef source) {
  BIRContext context;
  DialectRegistry registry;
  registerTestDialect(registry);
  ParserConfig config(&context, registry);
  config.allowUnregisteredDialects();
  llvm::SourceMgr mgr;
  auto buffer = llvm::MemoryBuffer::getMemBufferCopy(source);
  TestCodeCompleteContext completion(
      op, SMLoc::getFromPointer(buffer->getBufferEnd()));
  mgr.AddNewSourceBuffer(std::move(buffer), {});

  // A completion request interrupts parsing before committing the fragment.
  // A custom parser can diagnose a partial token after suggesting candidates.
  // Keep those diagnostics local to the incomplete buffer.
  ScopedDiagnosticHandler handler(&context, [](Diagnostic &) {});
  Block block;
  if (succeeded(parseAsmSourceFile(mgr, &block, config, nullptr, &completion)))
    return op->emitOpError("expected parsing to stop at the cursor");
  if (!block.empty())
    return op->emitOpError("incomplete input appended operations");
  return success();
}
} // namespace test
