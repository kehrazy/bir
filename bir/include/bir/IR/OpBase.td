//===- OpBase.td - Instruction definitions -----------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_OPBASE_TD
#define BIR_IR_OPBASE_TD

include "mlir/IR/OpBase.td"

// ODS uses the dialect record to qualify mnemonics and C++ names. Instruction
// registration itself is per concrete type in the BIR context.
def BIR : Dialect {
  let name = "";
  let useStrictPropertiesInAssemblyFormat = 0;
  let cppNamespace = "::bir";
}

def DefaultFallThrough : NativeOpTrait<"DefaultFallThrough"> {
  let cppNamespace = "::bir::OpTrait";
}

class BIR_Op<string mnemonic, list<Trait> traits = []>
    : Op<BIR, mnemonic, !listconcat([DefaultFallThrough], traits)>;

class BIR_Attr<string cppType, string desc>
    : Attr<CPred<"::llvm::isa<" # cppType # ">($_self)">, desc> {
  let storageType = cppType;
  let returnType = cppType;
  let convertFromStorage = "$_self";
  let cppIncludes = ["bir/IR/BuiltinAttributes.h"];
}

def BIR_UnitAttr : BIR_Attr<"::bir::UnitAttr", "unit attribute"> {
  let isOptional = 1;
  let returnType = "bool";
  let convertFromStorage = "static_cast<bool>($_self)";
  let constBuilderCall = "($0 ? $_builder.getUnitAttr() : ::bir::UnitAttr())";
}

class BIR_StringBasedAttr : BIR_Attr<"::bir::StringAttr", "string"> {
  let constBuilderCall = "$_builder.getStringAttr($0)";
  let returnType = "::llvm::StringRef";
  let convertFromStorage = "$_self.getValue()";
}

def BIR_StringAttr : BIR_StringBasedAttr;
def BIR_SymbolNameAttr : BIR_StringBasedAttr;

def BIR_DenseI32ArrayAttr : BIR_Attr<"::bir::DenseI32ArrayAttr", "i32 array"> {
  let returnType = "::llvm::ArrayRef<int32_t>";
  let convertFromStorage = "$_self.asArrayRef()";
}

def BIR_DenseI64ArrayAttr : BIR_Attr<"::bir::DenseI64ArrayAttr", "i64 array"> {
  let returnType = "::llvm::ArrayRef<int64_t>";
  let convertFromStorage = "$_self.asArrayRef()";
}

def BIR_IntegerAttr : BIR_Attr<"::bir::IntegerAttr", "integer">;
def BIR_ArrayAttr : BIR_Attr<"::bir::ArrayAttr", "array">;
def BIR_SymbolRefAttr : BIR_Attr<"::bir::SymbolRefAttr", "symbol reference">;
def BIR_TypeAttr : BIR_Attr<"::bir::TypeAttr", "type attribute"> {
  let returnType = "::bir::Type";
  let convertFromStorage = "$_self.getValue()";
  let constBuilderCall = "::bir::TypeAttr::get($0)";
}
def BIR_DictionaryAttr : BIR_Attr<"::bir::DictionaryAttr", "dictionary">;

def BIR_AttrProp : Property<"::bir::Attribute", "attribute"> {
  let convertFromAttribute = [{
    $_storage = $_attr;
    return ::llvm::success();
  }];
}

def AnyValue : Type<CPred<"true">, "any value", "::bir::Type">;

def AnyBits : Type<CPred<"::llvm::isa<::bir::IntegerType>($_self)">,
                   "bit string", "::bir::IntegerType">;

class Bits<int width> : Type<
    And<[AnyBits.predicate,
         CPred<"::llvm::cast<::bir::IntegerType>($_self).getWidth() == "
               # width>]>,
    width # "-bit string", "::bir::IntegerType"> {
  let builderCall = "$_builder.getIntegerType(" # width # ")";
}

def SameOperandsAndResultType : NativeOpTrait<"SameOperandsAndResultType"> {
  let cppNamespace = "::bir::OpTrait";
}

#endif // BIR_IR_OPBASE_TD
