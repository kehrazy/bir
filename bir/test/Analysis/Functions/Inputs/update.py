"""Rebuild the annotated machine code for the whole-function lit tests.

Run with Clang, LLD and the LLVM object tools on PATH. The fixtures were
built with Clang 23. Review changed addresses and expectations separately.
The tests themselves only need the checked-in bytes and BIR tools.
"""

import re
import subprocess
import tempfile
from pathlib import Path


def build(test, temp):
    name, arch, *level = test.stem.split("-")
    source = Path(__file__).with_name(name + (".c" if level else ".S"))
    target = {"rv64": "riscv64", "x86": "x86_64"}[arch]
    flags = ["-target", target + "-unknown-elf", "-ffreestanding"]
    if level:
        flags += [
            "-" + level[0],
            "-fno-unroll-loops",
            "-fno-vectorize",
            "-fno-slp-vectorize",
        ]
    if arch == "rv64":
        flags += ["-march=rv64i", "-mabi=lp64", "-mno-relax"]
    subprocess.run(
        ["clang", *flags, "-c", source, "-o", "input.o"], cwd=temp, check=True
    )
    subprocess.run(
        [
            "ld.lld",
            "--image-base=0",
            "-e",
            name,
            "-Ttext=0x1000",
            "-o",
            "input.elf",
            "input.o",
        ],
        cwd=temp,
        check=True,
    )
    subprocess.run(
        [
            "llvm-objcopy",
            "-O",
            "binary",
            "--only-section=.text",
            "input.elf",
            "code.bin",
        ],
        cwd=temp,
        check=True,
    )
    code = (temp / "code.bin").read_bytes()
    disassembly = subprocess.check_output(
        ["llvm-objdump", "-d", "--no-show-raw-insn", "input.elf"], cwd=temp, text=True
    )
    offsets = {
        int(pc, 16) - 0x1000: " ".join(asm.split()).split(" <")[0]
        for pc, asm in re.findall(
            r"^\s*([0-9a-f]+):\s+([^\n]+)", disassembly, re.MULTILINE
        )
    }
    if not code or min(offsets) != 0 or max(offsets) >= len(code):
        raise ValueError(f"{test}: unexpected .text layout")
    lines = []
    for start, end in zip(offsets, [*offsets, len(code)][1:]):
        raw = code[start:end].hex(" ")
        lines.append(f"{raw:23s} # {start + 0x1000:04x}: {offsets[start]}\n")
    # Keep the independent, hand-written model above the disassembly intact.
    source, recipe = test.read_text().split("\n---\n", 1)
    header, _ = source.rstrip().rsplit("\n\n", 1)
    test.write_text(header + "\n\n" + "".join(lines) + "\n---\n" + recipe)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        for path in sorted(Path(__file__).resolve().parents[1].glob("*.test")):
            build(path, Path(temp))
