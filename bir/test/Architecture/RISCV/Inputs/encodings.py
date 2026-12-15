# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Exercise concrete encodings directly from riscv-opcodes in lit."""

import argparse
import sys
from pathlib import Path

root = Path(__file__).absolute().parents[4] / "third-party/riscv-opcodes"
sys.path.insert(0, str(root / "src"))
from riscv_opcodes.constants import arg_lut
from riscv_opcodes.shared_utils import create_inst_dict


def samples(sources, pseudo):
    # Use distinct aligned registers. Keep v0 free for predication.
    registers = {
        "rd": 8,
        "rs1": 16,
        "rs2": 24,
        "vd": 8,
        "vs1": 16,
        "vs2": 24,
        "vs3": 8,
        "fd": 8,
        "fs1": 16,
        "fs2": 24,
        "fs3": 4,
        "vm": 1,
        "csr": 0x340,
        "c_rlist": 6,
        "c_sreg2": 2,
    }
    # Alias files name their canonical instructions in the $pseudo_op
    # directive. Decode those bytes under the canonical spelling.
    for source in sources:
        aliases = {}
        if pseudo or source.endswith("_aliases"):
            for line in (root / "extensions" / source).read_text().splitlines():
                if line.startswith("$pseudo_op"):
                    _, canonical, alias, *_ = line.split()
                    aliases[alias.replace(".", "_")] = canonical.split("::")[1]
        records = create_inst_dict([source])
        if not records:
            raise ValueError(f"no records for {source}")
        if pseudo:
            # Only the additional pseudo-ops, leaving their parents to the
            # main corpus. In particular, keep the canonical CSR instructions.
            all_ops = create_inst_dict([source], include_pseudo=True)
            records = {name: r for name, r in all_ops.items() if name not in records}
        for name, record in records.items():
            bits = int(record["match"], 0)
            for operand in record["variable_fields"]:
                dest, _, duplicated = operand.partition("=")
                hi, lo = arg_lut[dest]
                value = registers.get(duplicated or dest, 1)
                assert value < 1 << (hi - lo + 1)
                bits |= value << lo
            size = 4 if bits & 3 == 3 else 2
            name = name.removesuffix("_pseudo")
            spelling = name.removesuffix("_rv32").replace("_", ".")
            yield aliases.get(name, spelling), bits.to_bytes(size, "little")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--pseudo", action="store_true")
    parser.add_argument("sources", nargs="+")
    args = parser.parse_args()
    if args.check:
        actual = [line[3:].strip() for line in sys.stdin if line.startswith("// ")]
        expected = list(samples(args.sources, args.pseudo))
        for (name, data), found in zip(expected, actual):
            if found != name:
                sys.exit(f"{data.hex(' ')}: expected {name}, decoded {found}")
        if len(actual) != len(expected):
            sys.exit(f"expected {len(expected)} instructions, decoded {len(actual)}")
        print(f"verified {len(actual)} instructions")
        return
    for name, data in samples(args.sources, args.pseudo):
        print(f"{data.hex(' ')} # {name}")


if __name__ == "__main__":
    main()
