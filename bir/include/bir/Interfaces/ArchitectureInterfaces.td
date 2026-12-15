//===- ArchitectureInterfaces.td - Architecture capabilities *- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_ARCHITECTUREINTERFACES_TD
#define BIR_INTERFACES_ARCHITECTUREINTERFACES_TD

include "bir/IR/Interface.td"

def HasStackInterface : ObjectInterface<"HasStackInterface"> {
  let description = [{
    A byte-addressable stack relative to an implicit input on entry.
    An evaluation stack alone does not provide this capability.
  }];
  let methods = [
    InterfaceMethod<"Return the stack pointer for this configuration.",
                    "::bir::Value", "getStackPointer">
  ];
}

def StorageAliasInterface : ObjectInterface<"StorageAliasInterface"> {
  let description = [{
    A write to one input can affect the contents of another. Each group
    describes pairwise overlaps. Groups may intersect without implying
    transitive aliasing.
  }];
  let methods = [
    InterfaceMethod<"Visit groups of overlapping inputs.", "void",
                    "getStorageAliases", (ins
        "::llvm::function_ref<void(::llvm::ArrayRef<::bir::Value>)>":$visit)>
  ];
}

#endif // BIR_INTERFACES_ARCHITECTUREINTERFACES_TD
