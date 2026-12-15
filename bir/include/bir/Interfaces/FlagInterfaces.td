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
      Return the bare name of a flag in the architecture's assembly scope.
      An empty name keeps the typed attribute in the dictionary.
    }], "::llvm::StringRef", "getFlagName", (ins "::bir::Attribute":$flag),
        [{}], [{ return {}; }]>,
    InterfaceMethod<"Return flags read by this expression.",
        "::llvm::ArrayRef<::bir::Attribute>", "getReadFlags",
        (ins), [{}], [{ return {}; }]>,
    InterfaceMethod<"Return flags left undefined by this expression.",
        "::llvm::ArrayRef<::bir::Attribute>", "getUndefinedFlags",
        (ins), [{}], [{ return {}; }]>,
    InterfaceMethod<"Return whether the writes depend on runtime operands.",
        "bool", "isConditional", (ins), [{}], [{ return false; }]>,
    InterfaceMethod<[{
      Return the flags affected by this write without building expressions.
    }], "::llvm::ArrayRef<::bir::Attribute>", "getWrittenFlags">,
    InterfaceMethod<[{
      Return whether this flag group is defined for the given operation.
    }], "bool", "supportsProducer", (ins "::bir::Instruction *":$producer)>,
    InterfaceMethod<[{
      Build the requested condition from the producer. Return failure if this
      write alone does not determine the condition.
    }], "::bir::FailureOr<::bir::Value>", "materializeCondition",
        (ins "::bir::OpBuilder &":$builder,
             "::bir::Instruction *":$producer, "::bir::Attribute":$condition)>
  ];
}

def FlagConditionAttrInterface : AttrInterface<"FlagConditionAttrInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/FlagInterfaces.h"];
  let description = [{
    A target predicate on the flags reaching an expression. The predicate
    names its inputs without choosing a producer or evaluating it.
  }];
  let methods = [
    InterfaceMethod<"Return the flags this predicate reads.",
        "::bir::FlagWriteAttrInterface", "getFlagEffects">
  ];
}

def FlagsInterface : OpInterface<"FlagsInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/Interfaces/FlagInterfaces.h"];
  let description = [{
    Flag effects local to this expression. The same operation may have
    different effects at different sites, including no flag access at all.
  }];
  let methods = [
    InterfaceMethod<"Return the target's effects, if present.",
        "::bir::FlagWriteAttrInterface", "getFlagsAttr">
  ];
  let extraClassDeclaration = [{
    ::llvm::ArrayRef<::bir::Attribute> getReadFlags();
    ::llvm::ArrayRef<::bir::Attribute> getWrittenFlags();
    ::llvm::ArrayRef<::bir::Attribute> getUndefinedFlags();
    bool isConditional();

    /// Build a condition from this exact producer and its current operands.
    ::bir::FailureOr<::bir::Value> materializeCondition(
        ::bir::OpBuilder &builder, ::bir::Attribute condition);
  }];
}

// The generated accessors share their backing arrays across producers.
// As with decoded writes, a flag made undefined kills its previous value.
class FlagWriteAttr<Dialect dialect, string name, string attrMnemonic,
                    list<AttrDef> flags, list<AttrDef> undefined = [],
                    list<AttrDef> reads = []>
    : AttrDef<dialect, name, [DeclareAttrInterfaceMethods<FlagWriteAttrInterface>]> {
  let mnemonic = attrMnemonic;
  let summary = attrMnemonic # " flag write";
  let hasCustomAssemblyFormat = 1;
  let extraClassDefinition = [{
    ::bir::Attribute $cppClass::parse(::bir::AsmParser &parser, ::bir::Type) {
      return get(parser.getContext());
    }

    void $cppClass::print(::bir::AsmPrinter &) const {}
  }];
  let parameters = (ins ArrayRefParameter<"::bir::Attribute">:$readFlags,
                        ArrayRefParameter<"::bir::Attribute">:$writtenFlags,
                        ArrayRefParameter<"::bir::Attribute">:$undefinedFlags);
  let skipDefaultBuilders = 1;
  let builders = [
    AttrBuilder<(ins), [{
      return $_get($_ctxt, ::llvm::ArrayRef<::bir::Attribute>{
        }] # !interleave(!foreach(flag, reads,
              flag.cppType # "::get($_ctxt)"), ", ") # [{
      }, ::llvm::ArrayRef<::bir::Attribute>{
        }] # !interleave(!foreach(flag, !listconcat(flags, undefined),
              flag.cppType # "::get($_ctxt)"), ", ") # [{
      }, ::llvm::ArrayRef<::bir::Attribute>{
        }] # !interleave(!foreach(flag, undefined,
              flag.cppType # "::get($_ctxt)"), ", ") # [{
      });
    }]>
  ];
}

#endif // BIR_INTERFACES_FLAGINTERFACES_TD
