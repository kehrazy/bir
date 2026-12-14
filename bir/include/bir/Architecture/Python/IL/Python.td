//===- Python.td - Python instructions ---------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_PYTHON_IL_PYTHON_TD
#define BIR_ARCHITECTURE_PYTHON_IL_PYTHON_TD

include "bir/IR/OpBase.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def Python : Dialect {
  let name = "python";
  let cppNamespace = "::bir::python";
}

class Python_Op<string mnemonic, list<Trait> traits = []>
    : Op<Python, mnemonic, traits>;

def Python_Object : TypeDef<Python, "Object"> {
  let summary = "A Python object";
  let mnemonic = "object";
}

def Python_Local : TypeDef<Python, "Local"> {
  let summary = "A local slot in a Python frame";
  let mnemonic = "local";
}

class Python_LocalOp<string mnemonic>
    : Python_Op<mnemonic, [DeclareOpInterfaceMethods<MemoryEffectsOpInterface>]> {
  let extraClassDefinition = [{
    void $_cppClass::getEffects(
        ::llvm::SmallVectorImpl<::bir::MemoryEffects::EffectInstance> &effects) {
      getContext()->getOrLoadArchitecture<::bir::Python>()
          ->getEffects(*this, effects);
    }
  }];
}

def Python_LoadFast : Python_LocalOp<"load_fast"> {
  let summary = "Read a bound fast local";
  let arguments = (ins Python_Local:$local);
  let results = (outs Python_Object:$result);
}

def Python_StoreFast : Python_LocalOp<"store_fast"> {
  let summary = "Bind a fast local to a Python object";
  let arguments = (ins Python_Local:$local, Python_Object:$value);
}

def Python_BinaryAdd : Python_Op<"binary_add"> {
  let summary = "Invoke Python addition";
  let arguments = (ins Python_Object:$lhs, Python_Object:$rhs);
  let results = (outs Python_Object:$result);
}

def Python_ReturnValue : Python_Op<"return_value", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let arguments = (ins Python_Object:$value);
  let extraClassDefinition = [{
    ::bir::ControlFlow $_cppClass::getControlFlow() {
      return getContext()->getOrLoadArchitecture<::bir::Python>()
          ->getControlFlow(*this);
    }
  }];
}

#endif // BIR_ARCHITECTURE_PYTHON_IL_PYTHON_TD
