//===- Python.td - Python architecture ---------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "bir/Architecture/ArchitectureBase.td"

def Python : Architecture<"python"> {
  let summary = "Python bytecode";
}
