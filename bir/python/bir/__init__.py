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


class LiftError(ValueError):
    """Failure to lift a stream, with its byte range when available."""

    offset: int | None
    length: int | None


__all__ = [
    "LiftError",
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
