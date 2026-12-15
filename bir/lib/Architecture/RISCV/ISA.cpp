//===- ISA.cpp - RISC-V ISA configuration ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Architecture/RISCV/ISA.h"
#include "bir/IR/Diagnostics.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/StringExtras.h"

using namespace bir;
using namespace bir::riscv;

#include "bir/Architecture/RISCV/RISCVEnums.cpp.inc"

namespace {
struct ExtensionInfo {
  Version version;
  bool experimental;
  unsigned minVLen;
  ArrayRef<Extension> implies;
};
} // namespace

#include "bir/Architecture/RISCV/RISCVExtensionInfo.cpp.inc"

Version riscv::getVersion(Extension extension) {
  return getExtensionInfo(extension).version;
}

unsigned ISA::getFLen() const {
  if (hasExtension(Extension::Q))
    return 128;
  if (hasExtension(Extension::D))
    return 64;
  return hasExtension(Extension::F) ? 32 : 0;
}

unsigned ISA::getMinVLen() const {
  unsigned bits = 0;
  for (Extension ext : extensions)
    bits = std::max(bits, getExtensionInfo(ext).minVLen);
  return bits;
}

namespace {
/// Single-letter extensions can be concatenated. Multi-letter names run
/// to the next underscore and can contain digits (e.g. zve32x1p0).
StringRef parseExtensionName(StringRef &input) {
  StringRef name = input.take_front();
  if (StringRef("zsx").contains(input.front())) {
    name = input.take_until([](char c) { return c == '_'; });
    StringRef prefix = name.rtrim("0123456789");
    if (prefix != name && prefix.size() > 1 && prefix.ends_with("p") &&
        llvm::isDigit(prefix[prefix.size() - 2]))
      prefix = prefix.drop_back().rtrim("0123456789");
    name = prefix;
  }
  input = input.drop_front(name.size());
  return name;
}
} // namespace

FailureOr<ISA> ISA::parse(Location loc, StringRef name,
                          bool enableExperimentalExtensions) {
  auto error = [&] {
    auto diag = emitError(loc);
    diag << "invalid RISC-V ISA '" << name << "': ";
    return diag;
  };
  std::string normalized = name.lower();
  StringRef input = normalized;
  ISA isa;
  if (input.consume_front("rv32"))
    isa.xlen = 32;
  else if (!input.consume_front("rv64"))
    return error() << "expected 'rv32' or 'rv64'";
  if (input.empty() || !StringRef("ieg").contains(input.front()))
    return error() << "expected base 'i', 'e' or 'g'";

  llvm::SmallSetVector<Extension, 8> extensions;
  bool multiLetter = false;
  while (!input.empty()) {
    if (!extensions.empty() && input.consume_front("_") &&
        (input.empty() || input.front() == '_'))
      return error() << "expected extension after '_'";
    StringRef spelling = parseExtensionName(input);
    if (spelling == "g" && extensions.empty()) {
      // G is an abbreviation, not a separately versioned extension.
      for (Extension ext :
           {Extension::I, Extension::M, Extension::A, Extension::F,
            Extension::D, Extension::Zicsr, Extension::Zifencei})
        extensions.insert(ext);
      continue;
    }
    auto ext = symbolizeExtension(spelling);
    if (!ext)
      return error() << "unknown extension '" << spelling << "'";
    if (!extensions.empty() && (*ext == Extension::I || *ext == Extension::E))
      return error() << "base '" << spelling
                     << "' must appear only at the start";
    if (multiLetter && spelling.size() == 1)
      return error() << "single-letter extension '" << spelling
                     << "' follows a multi-letter extension";
    multiLetter = spelling.size() > 1;
    if (!extensions.insert(*ext))
      return error() << "duplicate extension '" << spelling << "'";

    ExtensionInfo info = getExtensionInfo(*ext);
    if (info.experimental && !enableExperimentalExtensions)
      return error()
             << "requires '--riscv-experimental-extensions' for extension '"
             << spelling << "'";
    if (input.empty() || !llvm::isDigit(input.front())) {
      if (info.experimental && info.version.minor != 0)
        return error()
               << "experimental extension requires explicit version for '"
               << spelling << "'";
      continue;
    }
    unsigned major, minor = 0;
    if (input.consumeInteger(10, major) ||
        (input.consume_front("p") && input.consumeInteger(10, minor)))
      return error() << "malformed version for extension '" << spelling << "'";
    if (info.experimental && info.version.minor == 0)
      return error() << "no published version for '" << spelling << "'";
    if (major != info.version.major || minor != info.version.minor)
      return error() << "unsupported version number " << major << "." << minor
                     << " for extension '" << spelling << "'";
  }

  // Traverse direct implications once per extension. Explicitly naming
  // an implied extension is valid regardless of declaration order.
  for (size_t i = 0; i < extensions.size(); ++i)
    extensions.insert_range(getExtensionInfo(extensions[i]).implies);

  auto has = [&](Extension ext) { return extensions.contains(ext); };
  if (has(Extension::C) && has(Extension::D))
    extensions.insert(Extension::Zcd);
  if (isa.xlen == 32 && (has(Extension::C) || has(Extension::Zce)) &&
      has(Extension::F))
    extensions.insert(Extension::Zcf);

  if (has(Extension::F) && has(Extension::Zfinx))
    return error() << "'f' and 'zfinx' extensions are incompatible";
  if (isa.xlen != 32 && (has(Extension::Zcf) || has(Extension::Zilsd)))
    return error() << "'" << (has(Extension::Zcf) ? "zcf" : "zilsd")
                   << "' requires RV32";
  if (has(Extension::Zcf) && has(Extension::Zclsd))
    return error() << "'zcf' and 'zclsd' use overlapping encodings";
  if (has(Extension::Zcd))
    for (Extension ext : {Extension::Zcmp, Extension::Zcmt, Extension::Zclsd})
      if (has(ext))
        return error() << "'zcd' and '" << stringifyExtension(ext)
                       << "' use overlapping encodings";
  if (has(Extension::Zvl32b) && !has(Extension::Zve32x))
    return error() << "a minimum vector length requires a vector extension";

  isa.extensions.assign(extensions.begin(), extensions.end());
  llvm::sort(isa.extensions);
  return isa;
}
