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

def Python_BinaryAdd : Python_Op<"binary_add"> {
  let summary = "Dispatch Python addition, including reflected and user-defined methods";
  let arguments = (ins Python_Object:$lhs, Python_Object:$rhs);
  let results = (outs Python_Object:$result);
  let assemblyFormat = "`(` $lhs `,` $rhs `)` `:` type($result) attr-dict";
}

#endif // BIR_ARCHITECTURE_PYTHON_IL_PYTHON_TD
