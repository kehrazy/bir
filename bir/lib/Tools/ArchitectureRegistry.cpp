//===- ArchitectureRegistry.cpp - Architecture command-line parsing -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/Tools/ArchitectureRegistry.h"

using namespace bir;

LogicalResult ArchitectureRegistry::addToRegistry(DialectRegistry &registry,
                                                  Location loc,
                                                  StringRef defaultArch) const {
  const Entry *info = selected.getValue();
  if (!info && !defaultArch.empty()) {
    auto it = entries.find(defaultArch);
    if (it == entries.end())
      return emitError(loc)
             << "unregistered architecture '" << defaultArch << "'";
    info = &it->second;
  }

  // Reject options for other architectures, independent of argument order.
  for (const auto &entry : entries) {
    if (&entry.second == info)
      continue;
    for (const auto &[name, flag] : *entry.second.flags)
      if (flag->getNumOccurrences())
        return emitError(loc) << "--" << name << " requires --"
                              << selected.ArgStr << "=" << entry.getKey();
  }
  return info ? info->configure(registry, loc) : success();
}
