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
include "mlir/IR/AttrTypeBase.td"

def FlagWriteAttrInterface : AttrInterface<"FlagWriteAttrInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/FlagInterfaces.h"];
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

// The generated accessor implements getWrittenFlags(). Its backing array is
// copied into the attribute allocator and shared by producers in this context.
class FlagWriteAttr<Dialect dialect, string name, string attrMnemonic,
                    list<AttrDef> flags, string target>
    : AttrDef<dialect, name, [FlagWriteAttrInterface]> {
  let mnemonic = attrMnemonic;
  let summary = attrMnemonic # " flag write";
  let parameters = (ins ArrayRefParameter<"::bir::Attribute">:$writtenFlags);
  let skipDefaultBuilders = 1;
  let builders = [
    AttrBuilder<(ins), [{
      return $_get($_ctxt, ::llvm::ArrayRef<::bir::Attribute>{
        }] # !interleave(!foreach(flag, flags,
              flag.cppType # "::get($_ctxt)"), ", ") # [{
      });
    }]>
  ];
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    ::bir::FailureOr<::bir::Value> materializeCondition(
        ::bir::OpBuilder &builder, ::bir::Instruction *producer,
        ::bir::Attribute condition) const;
  }];
  let extraClassDefinition = [{
    void $cppClass::print(::bir::AsmPrinter &printer) const {
      printer << '#' << name;
    }

    ::bir::FailureOr<::bir::Value> $cppClass::materializeCondition(
        ::bir::OpBuilder &builder, ::bir::Instruction *producer,
        ::bir::Attribute condition) const {
      if (!producer || !condition || producer->getContext() != getContext() ||
          builder.getContext() != getContext() ||
          condition.getContext() != getContext())
        return ::bir::failure();
      return getContext()->getOrLoadArchitecture<}] # target # [{>()
          ->materializeCondition(*this, builder, producer, condition);
    }
  }];
}

#endif // BIR_INTERFACES_FLAGINTERFACES_TD
