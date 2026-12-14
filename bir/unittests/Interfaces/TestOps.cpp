//===- TestOps.cpp - Interface test operations ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "TestOps.h"

#define GET_OP_CLASSES
#include "TestOps.cpp.inc"

using namespace bir;

ControlFlow test::Halt::getControlFlow() { return ControlFlow::getTrap(); }
