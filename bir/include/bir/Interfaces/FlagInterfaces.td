//===- FlagInterfaces.td - Deferred flag semantics ---------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_INTERFACES_FLAGINTERFACES_TD
#define BIR_INTERFACES_FLAGINTERFACES_TD

include "bir/IR/Interface.td"

def FlagWriteAttrInterface : AttrInterface<"FlagWriteAttrInterface"> {
  let cppNamespace = "::bir";
  let description = [{
    A target-defined flag write type on a producer expression. Flag identities
    and conditions belong to the target. An analysis supplies the reaching
    producer when it needs a condition.
  }];
  let methods = [
    InterfaceMethod<[{
      Return the flags affected by this write without building expressions.
    }], "::llvm::ArrayRef<::bir::Attribute>", "getWrittenFlags">,
    InterfaceMethod<[{
      Build the requested condition from the producer. Return failure if this
      write alone does not determine the condition.
    }], "::bir::FailureOr<::bir::Value>", "materializeCondition",
        (ins "::bir::OpBuilder &":$builder,
             "::bir::Instruction *":$producer, "::bir::Attribute":$condition)>
  ];
}

#endif // BIR_INTERFACES_FLAGINTERFACES_TD
