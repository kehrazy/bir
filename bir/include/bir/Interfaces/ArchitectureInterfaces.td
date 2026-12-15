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
    transitive aliasing. Give fixed integer slices their bit offsets to
    distinguish full overwrites from updates that preserve earlier bits.
  }];
  let methods = [
    InterfaceMethod<"Visit groups of overlapping inputs.", "void",
                    "getStorageAliases", (ins
        "::llvm::function_ref<void(::llvm::ArrayRef<::bir::StorageAlias>)>":$visit)>
  ];
}

def CallingConventionInterface : ObjectInterface<"CallingConventionInterface"> {
  let description = [{
    A configured calling convention can identify incoming argument locations.
    Slot numbers refer to the integer argument sequence. They do not imply a
    complete source signature or a type for any unused argument.
  }];
  let methods = [
    InterfaceMethod<"Return the incoming integer argument slot, if known.",
                    "::std::optional<unsigned>", "getIntegerArgumentSlot",
                    (ins "::bir::Value":$input)>
  ];
}

#endif // BIR_INTERFACES_ARCHITECTUREINTERFACES_TD
