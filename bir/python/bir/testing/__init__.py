# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Build test inputs and resolve named expressions against native BIR.

Each .test describes one input. Lines beginning with `//# file: name` start
virtual files, followed by a line containing `---` and Python assertions.
Mark a hex or assembly instruction on the next line with `## ^? name`.
In BIR, align the caret in `// ^? name` with the operation token. Index the
program by name to retrieve the original instruction and its analysis views.

Use `lift("input.hex", arch="x86")`, `lift(compile("input.c", arch="x86"))`
or `parse("input.bir")` in the test body. A supplemental `snapshot(text)`
compares a full listing with its .il file. Use lit's `--param bless=1` to
refresh snapshots and review the diff before committing it.
"""

from __future__ import annotations

import re
import subprocess
from dataclasses import dataclass
from pathlib import Path

import bir


@dataclass
class Binary:
    code: bytes
    registry: bir.DialectRegistry
    address: int
    labels: dict[str, int]


def loaded_inputs(stmt):
    """Return names loaded directly from architecture inputs in a statement."""
    return {
        load.operands[0].name
        for load in stmt.walk("load")
        if load.operands[0].owner is None
    }


def _registry(arch, isa):
    if arch == "x86" and not isa:
        return bir.x86_64()
    if arch == "riscv":
        return bir.riscv(isa or "rv64i")
    raise ValueError(f"unknown architecture configuration {arch!r} {isa!r}")


def _markers(lines):
    """Point to the previous source line, skipping consecutive markers."""
    previous = None
    seen = set()
    for i, line in enumerate(lines):
        match = re.fullmatch(r"\s*(?://|##)\s*\^\?\s+(\w+)\s*", line)
        if not match:
            previous = i
            continue
        name = match[1]
        if name in seen or previous is None or not lines[previous].strip():
            raise ValueError(f"invalid or duplicate marker {name!r} on line {i + 1}")
        seen.add(name)
        yield name, previous, line.index("^")


def parse(filename, *, arch=None, isa=None, abi="sysv"):
    """Resolve each caret against the operation token recorded by the parser."""
    text = Path(filename).read_text()
    lines = text.splitlines(keepends=True)
    offsets = []
    offset = 0
    for line in lines:
        offsets.append(offset)
        offset += len(line.encode())
    labels = {}
    for name, line, column in _markers(lines):
        if column >= len(lines[line].rstrip("\n")):
            raise ValueError(f"{filename}:{line + 1}: marker {name!r} outside source")
        labels[name] = offsets[line] + len(lines[line][:column].encode())
    if arch is None:
        return bir.parse(text, labels=labels)
    if arch == "x86":
        return bir.parse(text, bir.x86(abi=bir.X86ABI[abi]), labels)
    return bir.parse(text, _registry(arch, isa), labels)


def compile(*filenames, arch, isa=None, opt=0, address=0x1000):
    """Compile a freestanding text image. Assembly labels survive relaxation."""
    registry = _registry(arch, isa)
    flags = []
    if arch == "riscv":
        isa = isa or "rv64i"
        flags += [
            "-target",
            f"riscv{isa[2:4]}-unknown-elf",
            f"-march={isa}",
            "-mno-relax",
        ]
    else:
        flags += ["-target", "x86_64-unknown-elf"]

    objects = []
    symbols = {}
    for i, filename in enumerate(filenames):
        source = Path(filename)
        if source.suffix.lower() == ".s":
            lines = source.read_text().splitlines(keepends=True)
            for name, line, _ in list(_markers(lines)):
                if name in symbols:
                    raise ValueError(f"duplicate assembly marker {name!r}")
                symbol = f"__bir_mark_{name}"
                symbols[name] = symbol
                lines[line] = f"{symbol}:\n" + lines[line]
            source = source.with_name(f"marked-{i}{source.suffix}")
            source.write_text("".join(lines))
            options = []
        else:
            options = ["-ffreestanding", "-fno-stack-protector", f"-O{opt}"]
        obj = f"input-{i}.o"
        subprocess.run(["clang", *flags, *options, "-c", source, "-o", obj], check=True)
        objects.append(obj)

    subprocess.run(
        [
            "ld.lld",
            "--image-base=0",
            f"-Ttext={address:#x}",
            "-e",
            hex(address),
            "--no-relax",
            *objects,
            "-o",
            "image.elf",
        ],
        check=True,
    )
    subprocess.run(
        [
            "llvm-objcopy",
            "-O",
            "binary",
            "--only-section=.text",
            "image.elf",
            "image.bin",
        ],
        check=True,
    )
    labels = {}
    if symbols:
        nm = subprocess.check_output(
            ["llvm-nm", "--defined-only", "image.elf"], text=True
        )
        addresses = {s: int(pc, 16) for pc, _, s in map(str.split, nm.splitlines())}
        labels = {name: addresses[symbol] for name, symbol in symbols.items()}
    return Binary(Path("image.bin").read_bytes(), registry, address, labels)


def lift(
    binary,
    *,
    arch=None,
    mode="long64",
    microcode_update=True,
    abi="unknown",
    isa="rv64i",
    abi_names=False,
    vlen=0,
    experimental=False,
    address=0,
    live_outs=(),
    arguments=(),
):
    """Lift a compiled image or a machine-code fixture with optional labels."""
    if isinstance(binary, Binary):
        if arch is not None:
            raise ValueError("the compiled image already has an architecture")
        return bir.lift(
            binary.code,
            binary.registry,
            binary.address,
            binary.labels,
            live_outs,
            arguments,
        )

    labels = {}
    if isinstance(binary, bytes):
        code = binary
    else:
        lines = Path(binary).read_text().splitlines()
        chunks = []
        addresses = {}
        offset = address
        for line, text in enumerate(lines):
            data = bytes.fromhex(re.split(r"#|//", text)[0].replace(",", " "))
            if data:
                addresses[line] = offset
                offset += len(data)
                chunks.append(data)
        for name, line, _ in _markers(lines):
            labels[name] = addresses[line]
        code = b"".join(chunks)

    if arch == "x86":
        registry = bir.x86(bir.X86Mode[mode], bir.X86ABI[abi], microcode_update)
    elif arch == "riscv":
        registry = bir.riscv(isa, abi_names, vlen, experimental)
    else:
        raise ValueError(f"unknown architecture {arch!r}")
    return bir.lift(code, registry, address, labels, live_outs, arguments)
