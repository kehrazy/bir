#!/usr/bin/env python3
# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Build the selected RV32/RV64 decoders from the pinned riscv-opcodes."""

import argparse
import sys
from pathlib import Path

# Use the upstream parser directly, including its import and pseudo-op rules.
sys.path.insert(0, str(Path(__file__).parent.parent / "third-party/riscv-opcodes/src"))
from riscv_opcodes.constants import arg_lut, causes
from riscv_opcodes.shared_utils import create_inst_dict

BASES = ("rv32i", "rv32e", "rv64i", "rv64e")
EXTENSIONS = ("m", "c", "zicond", "zifencei", "zilx", "zicsr")


def parse_set(parser, value, choices):
    selected = set(filter(None, value.split(",")))
    for unknown in sorted(selected.difference(choices)):
        parser.error(f"unknown decoder selection '{unknown}'")
    return selected


def register_mask(fields):
    """RV32E and RV64E reserve the high bit of each full register field."""
    mask = 0
    for field in fields:
        if not field.startswith(("rd", "rs1", "rs2", "c_rs1", "c_rs2")):
            continue
        high, low = arg_lut[field]
        if high - low == 4:
            mask |= 1 << high
    return mask


def generate(output, bases, extensions):
    # Keep opcode identifiers stable for the lifter even in a reduced build.
    # Only emit matching code for XLENs and extensions requested by the build.
    opcodes = set()
    groups = {}
    for width in (32, 64):
        for source in ("i", *EXTENSIONS):
            directory = "unratified/" if source == "zilx" else ""
            records = create_inst_dict(
                [f"{directory}rv_{source}", f"{directory}rv{width}_{source}"]
            )
            if not records:
                raise ValueError(f"missing RV{width} {source} definitions")
            for name, record in records.items():
                name = name.removesuffix("_rv32")
                opcodes.add(name.upper())
                if source != "i" and source not in extensions:
                    continue
                # Zmmul and Zca share their encodings with M and C.
                feature = source.capitalize()
                if source == "c":
                    feature = "Zca"
                elif source == "m" and name.startswith("mul"):
                    feature = "Zmmul"
                mask = int(record["mask"], 0)
                match = int(record["match"], 0)
                # FENCE ignores its reserved rd and rs1 fields.
                reserved = (
                    0
                    if name.startswith("fence")
                    else register_mask(record["variable_fields"])
                )
                groups.setdefault((width, feature), []).append(
                    (name, mask, match, reserved)
                )

    print("// Generated from riscv-opcodes by gen-riscv.py. Do not edit.", file=output)
    print("#ifdef GET_RISCV_OPCODES\n#undef GET_RISCV_OPCODES", file=output)
    print("enum class ExceptionCode : uint8_t {", file=output)
    for code, name in causes:
        print(f"  {name.upper().replace(' ', '_')} = {code},", file=output)
    print("};", file=output)
    print("enum class Opcode : uint16_t {", file=output)
    for opcode in sorted(opcodes):
        print(f"  {opcode},", file=output)
    print("};\n#endif", file=output)
    print("#ifdef GET_RISCV_DECODER\n#undef GET_RISCV_DECODER", file=output)
    for width in (32, 64):
        selected = [base for base in sorted(bases) if base.startswith(f"rv{width}")]
        if not selected:
            continue
        test = f"isa.getXLen() == {width}"
        if len(selected) == 1:
            test += f" && isa.hasExtension(Extension::{selected[0][-1].upper()})"
        print(f"if ({test}) {{", file=output)
        print("  available = true;", file=output)
        for (xlen, feature), entries in sorted(groups.items()):
            if xlen != width:
                continue
            if feature != "I":
                print(f"  if (isa.hasExtension(Extension::{feature}))", file=output)
            print("  {", file=output)
            # Match C.ADDI16SP before C.LUI and C.EBREAK before C.JALR.
            for name, mask, match, reserved in sorted(
                entries, key=lambda entry: (-bin(entry[1]).count("1"), entry[0])
            ):
                print(
                    f'    add(Opcode::{name.upper()}, "{name.replace("_", ".")}", '
                    f"{mask:#010x}, {match:#010x}, {reserved:#010x});",
                    file=output,
                )
            print("  }", file=output)
        print("}", file=output)
    print("#endif", file=output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--bases", required=True, help="comma-separated RV32/RV64 bases"
    )
    parser.add_argument(
        "--extensions", required=True, help="comma-separated extensions"
    )
    parser.add_argument("-o", type=Path, required=True)
    args = parser.parse_args()
    bases = parse_set(parser, args.bases, BASES)
    if not bases:
        parser.error("select at least one base ISA")
    extensions = parse_set(parser, args.extensions, EXTENSIONS)
    with args.o.open("w", encoding="utf-8") as output:
        generate(output, bases, extensions)


if __name__ == "__main__":
    main()
