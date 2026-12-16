# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Native BIR instructions and their attached analysis views."""

from __future__ import annotations

from _bir import (
    MIL,
    X86ABI,
    Block,
    DialectRegistry,
    Instruction,
    Loop,
    Program,
    SSAValue,
    SSAView,
    Stack,
    StackObject,
    Type,
    Value,
    Variable,
    X86Mode,
    lift,
    parse,
    riscv,
    x86,
    x86_64,
)


class LiftError(ValueError):
    """Failure to lift a stream, with its byte range when available."""

    offset: int | None
    length: int | None


__all__ = [
    "MIL",
    "X86ABI",
    "Block",
    "DialectRegistry",
    "Instruction",
    "LiftError",
    "Loop",
    "Program",
    "SSAValue",
    "SSAView",
    "Stack",
    "StackObject",
    "Type",
    "Value",
    "Variable",
    "X86Mode",
    "lift",
    "parse",
    "riscv",
    "x86",
    "x86_64",
]
