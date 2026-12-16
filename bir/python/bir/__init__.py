# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Native BIR instructions and their attached analysis views."""

from _bir import (
    Block,
    DialectRegistry,
    Instruction,
    Loop,
    MIL,
    Program,
    SSAValue,
    SSAView,
    Stack,
    StackObject,
    Type,
    Value,
    Variable,
    lift,
    parse,
    riscv,
    X86ABI,
    X86Mode,
    x86,
    x86_64,
)

__all__ = [
    "Block",
    "DialectRegistry",
    "Instruction",
    "Loop",
    "MIL",
    "Program",
    "SSAValue",
    "SSAView",
    "Stack",
    "StackObject",
    "Type",
    "Value",
    "Variable",
    "lift",
    "parse",
    "riscv",
    "X86ABI",
    "X86Mode",
    "x86",
    "x86_64",
]
