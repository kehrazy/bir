//===- Diagnostic.cpp - Diagnostic unit tests -----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Builders.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/Support/raw_ostream.h"
#include "gtest/gtest.h"

using namespace bir;

namespace {
TEST(Diagnostic, SignedIntegerArguments) {
  BIRContext context;
  Diagnostic diagnostic(UnknownLoc::get(&context), DiagnosticSeverity::Note);
  const int64_t min = std::numeric_limits<int64_t>::min();
  const int64_t max = std::numeric_limits<int64_t>::max();
  diagnostic << min << ", " << max;

  ArrayRef<DiagnosticArgument> arguments = diagnostic.getArguments();
  ASSERT_EQ(arguments.size(), 3u);
  ASSERT_EQ(arguments[0].getKind(),
            DiagnosticArgument::DiagnosticArgumentKind::Integer);
  ASSERT_EQ(arguments[2].getKind(),
            DiagnosticArgument::DiagnosticArgumentKind::Integer);
  EXPECT_EQ(arguments[0].getAsInteger(), min);
  EXPECT_EQ(arguments[2].getAsInteger(), max);
  EXPECT_EQ(diagnostic.str(), "-9223372036854775808, 9223372036854775807");
}

TEST(Diagnostic, UnsignedIntegerArguments) {
  BIRContext context;
  Diagnostic diagnostic(UnknownLoc::get(&context), DiagnosticSeverity::Note);
  const uint64_t large = uint64_t{1} << 32;
  const uint64_t max = std::numeric_limits<uint64_t>::max();
  diagnostic << large << ", " << max;

  ArrayRef<DiagnosticArgument> arguments = diagnostic.getArguments();
  ASSERT_EQ(arguments.size(), 3u);
  ASSERT_EQ(arguments[0].getKind(),
            DiagnosticArgument::DiagnosticArgumentKind::Unsigned);
  ASSERT_EQ(arguments[2].getKind(),
            DiagnosticArgument::DiagnosticArgumentKind::Unsigned);
  EXPECT_EQ(arguments[0].getAsUnsigned(), large);
  EXPECT_EQ(arguments[2].getAsUnsigned(), max);
  EXPECT_EQ(diagnostic.str(), "4294967296, 18446744073709551615");
}

TEST(DiagnosticLifetime, TestCopiesConstCharStar) {
  const auto *expectedMessage = "Error 1, don't mutate this";

  // Copy expected message into a mutable container, and call the constructor.
  std::string myStr(expectedMessage);

  bir::BIRContext context;
  Diagnostic diagnostic(bir::UnknownLoc::get(&context),
                        DiagnosticSeverity::Note);
  diagnostic << myStr.c_str();

  // Mutate underlying pointer, but ensure diagnostic still has orig. message
  myStr[0] = '^';

  std::string resultMessage;
  llvm::raw_string_ostream stringStream(resultMessage);
  diagnostic.print(stringStream);
  ASSERT_STREQ(expectedMessage, resultMessage.c_str());
}

TEST(DiagnosticLifetime, TestLazyCopyStringLiteral) {
  char charArr[21] = "Error 1, mutate this";
  bir::BIRContext context;
  Diagnostic diagnostic(bir::UnknownLoc::get(&context),
                        DiagnosticSeverity::Note);

  // Diagnostic contains optimization which assumes string literals are
  // represented by `const char[]` type. This is imperfect as we can sometimes
  // trick the type system as seen below.
  //
  // Still we use this to check the diagnostic is lazily storing the pointer.
  auto addToDiagnosticAsConst = [&diagnostic](const char (&charArr)[21]) {
    diagnostic << charArr;
  };
  addToDiagnosticAsConst(charArr);

  // Mutate the underlying pointer and ensure the string does change
  charArr[0] = '^';

  std::string resultMessage;
  llvm::raw_string_ostream stringStream(resultMessage);
  diagnostic.print(stringStream);
  ASSERT_STREQ("^rror 1, mutate this", resultMessage.c_str());
}

TEST(DiagnosticLifetime, TestMetadataOwnsStringArgument) {
  bir::BIRContext context;
  Diagnostic diagnostic(bir::UnknownLoc::get(&context),
                        DiagnosticSeverity::Note);
  {
    std::string value = "metadata value";
    diagnostic.getMetadata().push_back(diagnostic.getStringArgument(value));
    value[0] = '^';
  }

  ArrayRef<DiagnosticArgument> metadata = diagnostic.getMetadata();
  ASSERT_EQ(metadata.size(), 1u);
  ASSERT_EQ(metadata[0].getKind(),
            DiagnosticArgument::DiagnosticArgumentKind::String);
  EXPECT_EQ(metadata[0].getAsString(), "metadata value");
}

TEST(Diagnostic, StructuredEvidence) {
  BIRContext context;
  Builder builder(&context);
  Location site = ByteRangeLoc::get(&context, 0x40, 4);
  Location related = ByteRangeLoc::get(&context, 0x20, 2);
  SmallVector<Diagnostic> reports;
  ScopedDiagnosticHandler handler(
      &context, [&](Diagnostic &diag) { reports.push_back(std::move(diag)); });
  auto view = builder.getStringAttr("payload");
  auto type = builder.getI32Type();
  {
    auto error = emitError(site)
                 << "expected " << type << diag::next << " in " << view;
    error.getUnderlyingDiagnostic()->getMetadata().emplace_back(view);
    error.attachNote(related) << "declared here";
    error.attachNote() << "same location";
    EXPECT_TRUE(reports.empty());
  }
  ASSERT_EQ(reports.size(), 1u);
  const Diagnostic &diag = reports.front();
  EXPECT_EQ(diag.getLocation(), site);
  EXPECT_EQ(diag.getSeverity(), DiagnosticSeverity::Error);
  ASSERT_EQ(diag.getArguments().size(), 4u);
  EXPECT_EQ(diag.getArguments()[1].getAsType(), type);
  EXPECT_EQ(diag.getArguments()[3].getAsAttribute(), view);
  ASSERT_EQ(diag.getMetadata().size(), 1u);
  EXPECT_EQ(diag.getMetadata()[0].getAsAttribute(), view);
  auto messages = diag.strs();
  ASSERT_EQ(messages.size(), 2u);
  EXPECT_EQ(messages[0], "expected 'i32'");
  EXPECT_EQ(messages[1], " in \"payload\"");
  auto notes = diag.getNotes();
  ASSERT_EQ(llvm::range_size(notes), 2u);
  EXPECT_EQ(notes.begin()->getLocation(), related);
  EXPECT_EQ(std::next(notes.begin())->getLocation(), site);
}

TEST(Diagnostic, ScopedRegistration) {
  BIRContext context, other;
  Location loc = UnknownLoc::get(&context);
  SmallVector<DiagnosticSeverity> seen;
  ScopedDiagnosticHandler outer(
      &context, [&](Diagnostic &diag) { seen.push_back(diag.getSeverity()); });
  {
    ScopedDiagnosticHandler inner(&context, [](Diagnostic &diag) {
      return success(diag.getSeverity() == DiagnosticSeverity::Error);
    });
    emitError(loc, "handled by inner");
    emitWarning(loc) << "warning";
    emitRemark(loc).abandon();
    emitRemark(UnknownLoc::get(&other));
  }
  emitRemark(loc);
  emitNote(loc);
  auto error = emitError(loc);
  EXPECT_TRUE(failed(error));
  error.report();
  EXPECT_EQ(seen, (SmallVector<DiagnosticSeverity>{
                      DiagnosticSeverity::Warning, DiagnosticSeverity::Remark,
                      DiagnosticSeverity::Note, DiagnosticSeverity::Error}));
}
} // namespace
