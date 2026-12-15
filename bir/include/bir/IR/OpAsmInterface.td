//===- OpAsmInterface.td - Expression assembly hooks -------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OPASMINTERFACE_TD
#define BIR_IR_OPASMINTERFACE_TD

include "bir/IR/Interface.td"

def OpAsmOpInterface : OpInterface<"OpAsmOpInterface"> {
  let cppNamespace = "::bir";
  let cppIncludes = ["bir/IR/OpImplementation.h"];
  let methods = [
    InterfaceMethod<[{
      Print a compact expression for display. Return false to use the
      operation's assembly format. Serialization always uses assembly.
    }], "bool", "printPretty", (ins "::bir::OpAsmPrinter &":$printer),
      "", "return false;">,
    InterfaceMethod<[{
      Provide names for the blocks in the regions of this operation.
    }], "void", "getAsmBlockNames",
      (ins "::bir::OpAsmSetBlockNameFn":$setNameFn), "", ";">,
    StaticInterfaceMethod<[{
      Return the default dialect for operations nested in this operation.
    }], "::llvm::StringRef", "getDefaultDialect", (ins), "", "return \"\";">,
    StaticInterfaceMethod<[{
      Return the infix spelling, or an empty string for other operations.
    }], "::llvm::StringRef", "getAsmOperator", (ins), "", "return \"\";">,
    StaticInterfaceMethod<[{
      Return the binding strength of the expression in its custom syntax.
      Larger values bind more tightly. Atomic expressions may omit the trait.
    }], "unsigned", "getAsmPrecedence", (ins), "", "return 0;">,
    StaticInterfaceMethod<[{
      Infer the result of an infix expression from the operand type.
    }], "::bir::Type", "getAsmResultType", (ins "::bir::Type":$operand),
        "", "return operand;">
  ];
}

class ResourceHandleParameter<string handleType, string desc = "">
    : AttrOrTypeParameter<handleType, desc> {
  let parser = "$_parser.parseResourceHandle<" # handleType # ">()";
  let printer = "$_printer.printResourceHandle($_self)";
}

#endif // BIR_IR_OPASMINTERFACE_TD
