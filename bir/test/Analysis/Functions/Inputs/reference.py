# /// script
# requires-python = ">=3.10"
# dependencies = ["unicorn==2.1.4"]
# ///
"""Regenerate the execution tests with 'uv run reference.py' after update.py.

Only regeneration needs a native LP64 C compiler and Unicorn. Run each
checked-in .text image with the same arguments. For C fixtures, also call
the original function on the host. Require agreement before writing the
shared input and output vectors used by lit.
"""

import ctypes
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import unicorn as uc
from unicorn import riscv_const as rv
from unicorn import x86_const as x86

HERE = Path(__file__).resolve().parent
CODE, DATA, STACK, EXIT = 0x1000, 0x4000, 0x9000, 0xC000
MAX = (1 << 64) - 1
HIGH = 1 << 63


def cases():
    for values, seed in [
        ([], MAX),
        ([2], MAX),
        ([HIGH + 1], HIGH),
        ([2, 4, HIGH, 0], 5),
        ([1, 3, 5, 7], MAX),
        ([0, MAX, HIGH, 9, 8, 1, 42], 17),
    ]:
        yield "fold", [DATA, len(values), seed], values
    for values, wanted in [
        ([], 1),
        ([0, 0, 0], 0),
        ([4, 0, 3, 0], 4),
        ([0, 5, 6, 0, 7, MAX, 0], MAX),
        ([4, 5, 6, 0, 0, HIGH, 0], 23),
    ]:
        yield "locate", [DATA, values.count(0), wanted], values
    for args in [[0, 0, 0], [1, 2, HIGH], [MAX, 1, 2], [HIGH, MAX, MAX]]:
        yield "distance", args, []
    for key in [0, DATA, MAX]:
        yield "stamp", [key, HIGH, DATA], [MAX, 41]
    for lhs, rhs in [(MAX, 2), (HIGH, HIGH), (HIGH, MAX), (HIGH - 1, 3)]:
        yield "wide", [lhs, rhs, DATA], [42, MAX]
    for lhs, rhs in [(MAX, 0), (HIGH, MAX), (0x123456789ABCDEF0, 0x87654321)]:
        yield "bytes", [lhs, rhs, DATA], [0, 0]
        yield "extend", [lhs, rhs, DATA], [0, 0]


def execute(path, args, memory):
    text = path.read_text().split("\n---\n", 1)[0].rstrip().rsplit("\n\n", 1)[1]
    code = bytes.fromhex(" ".join(line.split("#")[0] for line in text.splitlines()))
    is_x86 = "-x86" in path.stem
    if is_x86:
        cpu = uc.Uc(uc.UC_ARCH_X86, uc.UC_MODE_64)
        regs = [x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RDX]
        sp, fp = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RBP
        pc, result = x86.UC_X86_REG_RIP, x86.UC_X86_REG_RAX
    else:
        cpu = uc.Uc(uc.UC_ARCH_RISCV, uc.UC_MODE_RISCV64)
        regs = [rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A1, rv.UC_RISCV_REG_A2]
        sp, fp = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_S0
        pc, result = rv.UC_RISCV_REG_PC, rv.UC_RISCV_REG_A0

    cpu.mem_map(CODE, 4096, uc.UC_PROT_READ | uc.UC_PROT_EXEC)
    cpu.mem_write(CODE, code)
    cpu.mem_map(EXIT, 4096, uc.UC_PROT_EXEC)
    cpu.mem_map(STACK - 4096, 8192, uc.UC_PROT_READ | uc.UC_PROT_WRITE)
    if is_x86:
        cpu.mem_write(STACK, struct.pack("<Q", EXIT))
    else:
        cpu.reg_write(rv.UC_RISCV_REG_RA, EXIT)
    cpu.reg_write(sp, STACK)
    cpu.reg_write(fp, 0xB000)
    for reg, value in zip(regs, args, strict=True):
        cpu.reg_write(reg, value)
    fmt = f"<{len(memory)}Q"
    if memory:
        cpu.mem_map(DATA, 4096, uc.UC_PROT_READ | uc.UC_PROT_WRITE)
        cpu.mem_write(DATA, struct.pack(fmt, *memory))
    cpu.emu_start(CODE, EXIT, timeout=1000000, count=10000)
    if cpu.reg_read(pc) != EXIT:
        raise ValueError(f"{path}: did not return")
    # BIR's abstract return leaves the linkage adjustment to the caller.
    if cpu.reg_read(sp) != STACK + (8 if is_x86 else 0) or cpu.reg_read(fp) != 0xB000:
        raise ValueError(f"{path}: stack or frame pointer not restored")
    after = cpu.mem_read(DATA, 8 * len(memory)) if memory else b""
    return cpu.reg_read(result), list(struct.unpack(fmt, after))


def generate(name, inputs, lib):
    paths = sorted(HERE.parent.glob(f"{name}-*.test"))
    if not paths:
        raise ValueError(f"missing fixture for {name}")
    native = getattr(lib, name) if (HERE / f"{name}.c").is_file() else None
    if native:
        native.restype = ctypes.c_ulong
        native.argtypes = [ctypes.c_ulong] * 3
        if name != "distance":
            native.argtypes = [ctypes.POINTER(ctypes.c_ulong), *native.argtypes[1:]]

    results = []
    for args, memory in inputs:
        result, after = execute(paths[0], args, memory)
        for path in paths[1:]:
            if execute(path, args, memory) != (result, after):
                raise ValueError(
                    f"{path} disagrees with {paths[0]} for {args}, {memory}"
                )
        if native:
            buf = (ctypes.c_ulong * len(memory))(*memory)
            first = buf if name != "distance" else args[0]
            if native(first, *args[1:]) != result or list(buf) != after:
                raise ValueError(f"{paths[0]} disagrees with C for {args}, {memory}")
        case = {"args": args, "memory": memory, "result": result}
        if after != memory:
            case["after"] = after
        results.append(json.dumps(case))
    print(f"{name}: {len(inputs)} cases x {len(paths)} images")
    return "[\n  " + ",\n  ".join(results) + "\n]\n"


if __name__ == "__main__":
    if ctypes.sizeof(ctypes.c_ulong) != 8:
        raise ValueError("the C fixtures require 64-bit unsigned long")
    groups = {}
    for name, args, memory in cases():
        groups.setdefault(name, []).append((args, memory))
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "reference.so"
        compiler = ["xcrun", "clang"] if sys.platform == "darwin" else ["clang"]
        subprocess.run(
            [*compiler, "-shared", "-fPIC", *sorted(HERE.glob("*.c")), "-o", library],
            check=True,
            timeout=30,
        )
        lib = ctypes.CDLL(str(library))
        outputs = {name: generate(name, group, lib) for name, group in groups.items()}
    for name, data in outputs.items():
        (HERE / f"{name}.json").write_text(data)
