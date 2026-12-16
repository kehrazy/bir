#!/usr/bin/env python3
# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Build the selected RV32/RV64 decoders from the pinned riscv-opcodes."""

from __future__ import annotations

import argparse
import re
import sys
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

# Use the upstream parser directly, including its import and pseudo-op rules.
sys.path.insert(0, str(Path(__file__).parent.parent / "third-party/riscv-opcodes/src"))
from riscv_opcodes.constants import arg_lut, causes
from riscv_opcodes.shared_utils import create_inst_dict

BASES = ("rv32i", "rv32e", "rv64i", "rv64e")
BASE_SOURCES = ("i", "m", "c", "zicond", "zifencei", "zilx", "zicsr")
SYSTEM_SOURCES = (
    "system",
    "s",
    "h",
    "sdext",
    "smrnmi",
    "ssctr",
    "svinval",
    "svinval_h",
    "zicbo",
    "zicfilp",
    "zicfiss",
    "zicntr",
    "zihintntl",
    "zimop",
    "zcmop",
    "zcmp",
    "zcmt",
    "c_zicfiss",
    "c_zihintntl",
)
FLOAT_SOURCES = (
    "f",
    "d",
    "q",
    "zfh",
    "zfhmin",
    "zfbfmin",
    "f_zfa",
    "d_zfa",
    "q_zfa",
    "zfh_zfa",
    "d_zfhmin",
    "q_zfhmin",
    "c_f",
    "c_d",
    "zilsd",
    "zclsd",
)
BIT_SOURCES = (
    "zba",
    "zbb",
    "zbc",
    "zbs",
    "zcb",
    "zbkb",
    "zbkc",
    "zbkx",
    "zknd",
    "zkne",
    "zknh",
    "zksed",
    "zksh",
)
ATOMIC_SOURCES = ("a", "zacas", "zabha", "zabha_zacas", "zalasr", "zawrs")
VECTOR_DRAFTS = [
    "zvabd",
    "zvdot4a",
    "zvfbdota32f",
    "zvfofp4min",
    "zvfofp8min",
    "zvfqwbdota8f",
    "zvfqwdota8f",
    "zvfwbdota16bf",
    "zvfwdota16bf",
    "zvqwbdota8i",
    "zvqwdota8i",
    "zvzip",
    "zvtbase",
    "zvt16e",
    "zvt64e",
    "zvt8e",
    "zvtbf16fmm",
    "zvtdmm",
    "zvtfmm",
    "zvtfp16fmm",
    "zvti8i32mm",
    "zvtofp8fmm",
]
VECTOR_SOURCES = (
    "v",
    "zvbb",
    "zvbc",
    "zvfbfmin",
    "zvfbfwma",
    "zvkg",
    "zvkned",
    "zvknha",
    "zvksed",
    "zvksh",
)
HEADER = "// Generated from riscv-opcodes by gen-riscv.py. Do not edit."
X = "RISCV_XLen"
V = "RISCV_VReg"
F = "RISCV_FLen"
REF = "BIR_Ref"
READ = "MemRead"
WRITE = "MemWrite"
UPDATE = "MemRead, MemWrite"


@dataclass(frozen=True)
class Operand:
    name: str
    kind: str
    value: str
    effects: str

    def declaration(self):
        kind = self.kind
        if self.effects:
            kind = f'Arg<{kind}, "{self.name}", [{self.effects}]>'
        return f"{kind}:${self.name}"


@dataclass
class Operation:
    """One named ODS operation and the expressions supplying its arguments."""

    name: str
    description: str
    operands: list[Operand] = field(default_factory=list)
    result: str = ""
    result_type: str = ""
    destination: str = ""
    memory_effects: str = ""
    optional_mask: bool = False
    returns_control: bool = False
    setup: str = ""

    def arg(self, name, kind, value, effects=""):
        self.operands.append(Operand(name, kind, value, effects))

    def control(self, name, number, effects=READ):
        self.arg(name, "RISCV_ControlRef", f"csr({number:#x})", effects)

    def returns(self, kind, ty, dest):
        self.result = kind
        self.result_type = ty
        self.destination = dest

    @property
    def cpp_name(self):
        return "".join(part.capitalize() for part in self.name.split("_"))

    def emit_ods(self, out):
        args = [arg.declaration() for arg in self.operands]
        syntax = " `,` ".join(f"${arg.name}" for arg in self.operands)
        if self.optional_mask:
            args.append("Optional<RISCV_VReg>:$mask")
            syntax += " (`mask` $mask^)?"
        syntax = f"`(` {syntax} `)`" if syntax else ""
        if self.result:
            syntax += " `:` type($result)"
        traits = []
        # XLEN and VLEN vary across configurations, but not within an op.
        first = {}
        for arg in self.operands:
            if arg.kind not in (V, X, "RISCV_ControlRef"):
                continue
            other = first.setdefault(arg.kind, arg.name)
            if arg.name != other:
                traits.append(
                    f'TypesMatchWith<"register widths must match", "{other}", "{arg.name}", "$_self">'
                )
        if self.result == X and X in first:
            traits.append(
                f'TypesMatchWith<"result must have XLEN bits", "{first[X]}", "result", "$_self">'
            )
        if self.returns_control:
            traits.append("DeclareOpInterfaceMethods<ControlFlowInterface>")
        else:
            traits.append("DefaultFallThrough")
        if self.memory_effects:
            traits.append(f"MemoryEffects<[{self.memory_effects}]>")
        elif not any(arg.effects for arg in self.operands):
            traits.append("NoMemoryEffect")
        if self.result == V:
            traits.append(
                'TypesMatchWith<"result must match the destination register", "old", "result", "$_self">'
            )
        print(
            f'def RISCV_{self.cpp_name} : Op<RISCV, "{self.name}", [{", ".join(traits)}]> {{',
            file=out,
        )
        print(
            f'  let summary = "RISC-V {self.name.replace("_", ".").upper()}";', file=out
        )
        print(f"  let description = [{{ {self.description} }}];", file=out)
        print(f"  let arguments = (ins {', '.join(args)});", file=out)
        if self.result:
            print(f"  let results = (outs {self.result}:$result);", file=out)
        print(f'  let assemblyFormat = "{syntax} attr-dict";\n}}\n', file=out)

    def build(self):
        args = [arg.value for arg in self.operands]
        if self.result:
            args.insert(0, self.result_type)
        if self.optional_mask:
            args.append("mask()")
        expr = f"b.create<riscv::{self.cpp_name}>({', '.join(args)})"
        if self.destination:
            return self.destination.replace("{}", expr + ".getResult()")
        return expr


SIZES = {"b": 8, "h": 16, "w": 32, "d": 64, "q": 128}


@dataclass
class Expansion:
    """An encoding that expands directly into shared IL."""

    name: str
    expression: str
    setup: str = ""

    def emit_ods(self, out):
        pass

    def build(self):
        return self.expression


FLOAT_SIZES = {"h": 16, "bf16": 16, "w": 32, "s": 32, "d": 64, "q": 128}
FLOAT_CSR = {
    "frflags": "csrrs",
    "frrm": "csrrs",
    "frcsr": "csrrs",
    "fsflags": "csrrw",
    "fsrm": "csrrw",
    "fscsr": "csrrw",
    "fsflagsi": "csrrwi",
    "fsrmi": "csrrwi",
}


def float_op(name, record):
    """Retain RISC-V rounding, accrued exceptions and the exact operand precision."""
    fields = record["variable_fields"]
    short = name.removeprefix("c_").removesuffix("sp")
    if short in ("ld", "sd"):
        return Expansion(
            name + "_pair", f"transfer(64, {str(short == 'sd').lower()}, true)"
        )
    if short in ("flh", "flw", "fld", "flq", "fsh", "fsw", "fsd", "fsq"):
        return Expansion(
            name,
            f"transfer({SIZES[short[-1]]}, {str(short[1] == 's').lower()})",
        )
    parts = name.split("_")
    op = Operation(
        name,
        "Use the indicated precision on the unboxed bit patterns. Accrue exceptions in FFLAGS when supplied.",
    )
    if "fs1" in fields:
        size = FLOAT_SIZES[parts[-1]]
        options = (
            ", true"
            if name.startswith("fmv")
            else ", false, true"
            if parts[-1] == "bf16"
            else ""
        )
        for field_name, index in (
            ("fs1", "rs1"),
            ("fs2", "rs2"),
            ("fs3", "field(31,27)"),
        ):
            if field_name in fields:
                op.arg(field_name, f"Bits<{size}>", f"readFP({index}, {size}{options})")
    if name.startswith("fli_"):
        op.arg("index", "RISCV_Field<0, 31>", "b.getI8IntegerAttr(rs1)")
    elif "rs1" in fields:
        op.arg("input", X, "x(rs1)")
    if "rs2" in fields:
        op.arg("upper", X, "x(rs2)")
    if "rm" in fields:
        op.arg("rounding", "Bits<3>", "rounding()")
    if not name.startswith(("fmv", "fli", "fclass", "fsgnj")):
        op.control("exceptions", 1, UPDATE)
    if "fd" in fields:
        size = FLOAT_SIZES[parts[1]]
        op.returns(f"Bits<{size}>", f"b.getIntegerType({size})", "writeFP(rd, {})")
    else:
        op.returns(X, "word", "writeX({})")
    return op


def packed_op(name, record):
    """Expand P register fields, including pair fields sharing a bit with funct."""
    fields = record["variable_fields"]
    pair = "p_rd_p" in fields
    op = Operation(
        name,
        "Operate on the packed lanes of the input registers. Preserve the sticky saturation flag on non-saturating results.",
    )
    base = name.split("_")[0]
    kind = "Bits<64>" if pair else X
    # Ternary P encodings tie the accumulator input to the destination.
    if (
        "acc" in base
        or base.endswith(("adda", "addau", "addasu", "suba", "subau"))
        or base in ("mvm", "mvmn", "merge", "slx", "srx", "pabdsumau")
    ):
        op.arg("old", kind, "readPair(rd & 30)" if pair else "x(rd)")
    for reg in ("rs1", "rs2"):
        if reg in fields:
            op.arg(reg, X, f"x({reg})")
        elif f"p_{reg}_p" in fields:
            op.arg(reg, "Bits<64>", f"readPair({reg} & 30)")
    for operand in fields:
        if not operand.startswith(("p_w_uimm", "p_imm")):
            continue
        hi, lo = arg_lut[operand]
        if name in ("sati", "usati", "srari"):
            expr = "field(word.getWidth() == 32 ? 24 : 25, 20)"
        else:
            expr = f"field({hi}, {lo})"
        if operand.startswith("p_imm"):
            expr = f"llvm::SignExtend32<{hi - lo + 1}>({expr})"
        op.arg("immediate", X, f"imm({expr})")
    if (
        base.removeprefix("p").startswith(
            (
                "mulq",
                "nclip",
                "sabs",
                "sadd",
                "sas",
                "sati",
                "ssa",
                "ssh",
                "sslai",
                "ssub",
                "usati",
            )
        )
        or base == "pm2sadd"
    ):
        op.control("saturation", 9, UPDATE)
    op.returns(
        kind,
        "pairType()" if pair else "word",
        "writePair({})" if pair else "writeX({})",
    )
    return op


def system_op(name, record):
    fields = record["variable_fields"]
    if name.startswith("ssamoswap"):
        return atomic_op(name, 64)
    if name.startswith("mop_"):
        return Expansion(name, "writeX(imm(0))")
    if name == "pause":
        return Expansion(name, "b.create<Nop>(b.getUnitAttr())")
    if name == "c_mop_N":
        return Expansion(name, "b.nop()")
    if name == "cm_jalt":
        return Expansion(name, "tableJump()")
    op = Operation(
        name,
        "Preserve the architectural system operation and its implicit state.",
    )
    if name in ("sret", "mret", "mnret", "dret"):
        pc, status = {
            "sret": (0x141, 0x100),
            "mret": (0x341, 0x300),
            "mnret": (0x741, 0x744),
            "dret": (0x7B1, 0x7B0),
        }[name]
        op.control("pc", pc)
        op.control("status", status, UPDATE)
        op.returns_control = True
    elif name.startswith(("hlv", "hsv")):
        size = SIZES[name.split("_")[1][0]]
        load = name.startswith("hlv")
        op.arg(
            "guestAddress",
            f"RISCV_Memory<{size}>",
            f"b.deref(b.getIntegerType({size}),x(rs1))",
            READ if load else WRITE,
        )
        if load:
            op.returns(X, "word", "writeX({})")
        else:
            op.arg("data", X, "x(rs2)")
    elif name.startswith(("sfence", "hfence", "sinval", "hinval")):
        op.memory_effects = UPDATE
        if "rs1" in fields:
            op.arg("address", X, "x(rs1)")
            op.arg("addressSpace", X, "x(rs2)")
    elif name == "cbo_zero":
        op.arg("block", REF, "b.deref(b.getI8Type(),x(rs1))", WRITE)
    elif name in ("cbo_clean", "cbo_flush", "cbo_inval"):
        writeback = "UnitAttr()" if name == "cbo_inval" else "b.getUnitAttr()"
        invalidate = "UnitAttr()" if name == "cbo_clean" else "b.getUnitAttr()"
        return Expansion(
            name,
            f"b.create<Cache>(b.deref(b.getI8Type(), x(rs1)), {writeback}, {invalidate})",
        )
    elif name.startswith("prefetch_"):
        op.arg(
            "address", X, "b.add(x(rs1),imm(llvm::SignExtend32<12>(field(31,25) << 5)))"
        )
    elif name == "lpad":
        op.arg("label", "BIR_IntegerAttr", "b.getI32IntegerAttr(field(31,12))")
        op.arg("expected", X, "x(7)")
    elif name == "ssrdp":
        op.control("pointer", 0x011)
        op.returns(X, "word", "writeX({})")
    elif name.startswith(("sspush", "sspop", "c_sspush", "c_sspop")):
        op.control("pointer", 0x011, UPDATE)
        op.arg("link", X, "x(1)" if name.endswith("_x1") else "x(5)")
        effect = WRITE if "push" in name else READ
        op.memory_effects = effect
    elif name.startswith(("cm_push", "cm_pop")):
        push = name == "cm_push"
        op.setup = "auto regs = savedRegisters();"
        op.arg("sp", X, "arch.getX(2)", UPDATE)
        op.arg("adjustment", X, "stackAdjustment(regs.size())")
        if name == "cm_popretz":
            op.arg("zeroed", X, "arch.getX(10)", WRITE)
        op.arg(
            "registers",
            "Variadic<RISCV_XLen>",
            "regs",
            READ if push else WRITE,
        )
        op.memory_effects = WRITE if push else READ
        op.returns_control = name.startswith("cm_popret")
    elif name.startswith("cm_mv"):
        to_saved = name == "cm_mvsa01"
        op.arg("a0", X, "arch.getX(10)", READ if to_saved else WRITE)
        op.arg("a1", X, "arch.getX(11)", READ if to_saved else WRITE)
        op.arg("first", X, "saved(field(9,7))", WRITE if to_saved else READ)
        op.arg("second", X, "saved(field(4,2))", WRITE if to_saved else READ)
    elif name == "sctrclr":
        op.memory_effects = WRITE
    elif name != "wfi" and not name.startswith(("ntl_", "c_ntl_")):
        raise ValueError(f"unhandled system operation: {name}")
    return op


def scalar_crypto_op(name, record):
    """Scalar permutations, carry-less products and cryptographic rounds."""
    if not name.startswith(
        (
            "aes",
            "sha",
            "sm3",
            "sm4",
            "clmul",
            "xperm",
            "grevi",
            "gorci",
            "shfli",
            "unshfli",
            "zip",
            "unzip",
            "orc_b",
            "pack",
            "rev8",
            "brev8",
        )
    ):
        return None
    op = Operation(
        name,
        "Transform XLEN-bit operands using the selected scalar bit or cryptographic operation.",
    )
    fields = record["variable_fields"]
    op.arg("lhs", X, "x(rs1)")
    if "rs2" in fields:
        op.arg("rhs", X, "x(rs2)")
    for operand in ("shamtd", "shamtw"):
        if operand in fields:
            hi, lo = arg_lut[operand]
            op.arg("amount", X, f"imm(field({hi},{lo}))")
    for field_name in ("bs", "rnum"):
        if field_name in fields:
            hi, lo = arg_lut[field_name]
            op.arg(
                "byteIndex" if field_name == "bs" else "round",
                "RISCV_Field<0, 3>" if field_name == "bs" else "RISCV_Field<0, 10>",
                f"b.getI8IntegerAttr(field({hi},{lo}))",
            )
    op.returns(X, "word", "writeX({})")
    return op


def atomic_op(name, width):
    """AMOs return the sign-extended original value, even for unsigned min/max."""
    if name.startswith("wrs_"):
        op = Operation(
            name,
            "Wait for the reservation to be invalidated or for the implementation timeout.",
        )
        op.arg("reservation", REF, "arch.getReservation()", READ)
        return op
    action, suffix = name.split("_")
    size = SIZES[action[-1] if suffix in ("aq", "rl") else suffix]
    pair = size > width
    op = Operation(
        name + ("_pair" if pair else ""),
        "Perform one atomic access with the specified acquire and release ordering. "
        "Narrow returned values are sign-extended to XLEN.",
    )
    effects = UPDATE
    if action == "lr" or suffix == "aq":
        effects = READ
    elif action == "sc" or suffix == "rl":
        effects = WRITE
    op.arg(
        "address",
        f"RISCV_Memory<{size}>",
        f"b.deref(b.getIntegerType({size}),x(rs1))",
        effects,
    )
    if action in ("lr", "sc"):
        op.arg(
            "reservation",
            REF,
            "arch.getReservation()",
            WRITE if action == "lr" else UPDATE,
        )
    kind = f"Bits<{size}>" if pair else X
    if action == "amocas":
        op.arg("expected", kind, "readPair(rd)" if pair else "x(rd)")
    if action != "lr" and suffix != "aq":
        op.arg("data", kind, "readPair(rs2)" if pair else "x(rs2)")
    op.arg("acquire", "Bits<1>", "b.constant(b.getI1Type(),field(26,26))")
    op.arg("release", "Bits<1>", "b.constant(b.getI1Type(),field(25,25))")
    if suffix != "rl":
        op.returns(
            kind,
            "pairType()" if pair else "word",
            "writePair({})" if pair else "writeX({})",
        )
    return op


def tile_op(name, record):
    """Tile layout is selected dynamically. Keep state as a shaped reference."""
    fields = record["variable_fields"]
    op = Operation(
        name,
        "Use MTYPE to interpret the tile state. Matrix products accumulate into the selected tile.",
    )
    if name.startswith("mset"):
        op.control("config", 0xC23, UPDATE)
        if "rd" in fields:
            op.returns(X, "word", "writeX({})")
    else:
        op.control("config", 0xC23)
        effect = (
            READ
            if name.startswith(("vtse", "vtmv_v"))
            else WRITE
            if name in ("vtdiscard", "vtzero")
            else UPDATE
        )
        op.arg("tiles", REF, "arch.getTiles()", effect)

    if "vd" in fields:
        op.arg("old", V, "v(rd)")
        op.returns(V, "arch.getV(rd).getType()", "b.store(arch.getV(rd), {})")
    if name.startswith(("vtle", "vtse")):
        size = int(name[4:])
        op.arg(
            "base",
            f"RISCV_Memory<{size}>",
            f"b.deref(b.getIntegerType({size}),x(rs1))",
            READ if name.startswith("vtle") else WRITE,
        )
        op.arg("stride", X, "x(rs2)")
    else:
        for reg in ("rs1", "rs2", "vs2", "vs1"):
            if reg not in fields:
                continue
            if reg.startswith("v"):
                op.arg(reg, V, f"v(rs{reg[-1]})")
            else:
                op.arg(reg, X, f"x({reg})")
    for operand in fields:
        if operand.startswith("zvt_"):
            hi, lo = arg_lut[operand]
            op.arg(
                operand[4:],
                f"RISCV_Field<0, {(1 << (hi - lo + 1)) - 1}>",
                f"b.getI8IntegerAttr(field({hi},{lo}))",
            )
    if name.startswith("vtfmm"):
        op.control("rounding", 2)
        op.control("exceptions", 1, UPDATE)
    return op


def float_vector_expression(name, fields):
    """Interpret scalar and vector operands at the active floating-point SEW."""
    op, _, form = name.partition("_")
    lhs = "vectorRead(rs2)"
    rhs = "vectorRead(rs1)" if "vs1" in fields else "floatScalarRead(rs1)"
    if name == "vfmv_v_f":
        return f"writeVector({rhs}, false)"
    if name == "vfmerge_vfm":
        return f"writeVector(b.select(vectorMask(), {rhs}, {lhs}), false)"
    if name == "vfsqrt_v":
        return f"writeRoundedVector(b.sqrt({lhs}))"
    if form not in ("vv", "vf"):
        return None
    if op in ("vfmin", "vfmax"):
        fn = "minimumnumf" if op == "vfmin" else "maximumnumf"
        return f"writeWithExceptions(b.{fn}({lhs}, {rhs}))"
    if op in ("vmfeq", "vmfne", "vmflt", "vmfgt", "vmfle", "vmfge"):
        if op in ("vmfgt", "vmfge"):
            lhs, rhs = rhs, lhs
        if op in ("vmfeq", "vmfne"):
            cmp = f"b.eq({lhs}, {rhs})"
            if op == "vmfne":
                cmp = f"b.bitXor({cmp}, b.constant(getMaskType(vectorType()), 1))"
        elif op in ("vmfle", "vmfge"):
            cmp = f"orderedLessEqual({lhs}, {rhs})"
        else:
            cmp = f"b.lt({lhs}, {rhs})"
        return f"writeWithExceptions({cmp})"
    if op in ("vfrsub", "vfrdiv"):
        lhs, rhs = rhs, lhs
        op = op.replace("vfr", "vf")
    if op in ("vfadd", "vfsub", "vfmul", "vfdiv"):
        expr = f"b.{op.removeprefix('vf')}({lhs}, {rhs})"
    elif op in (
        "vfmacc",
        "vfnmacc",
        "vfmsac",
        "vfnmsac",
        "vfmadd",
        "vfnmadd",
        "vfmsub",
        "vfnmsub",
    ):
        # The destination supplies either the addend or a factor. Apply
        # signs before the single rounding, including under directed modes.
        factor, addend = lhs, "vectorRead(rd)"
        if op.endswith(("add", "sub")):
            factor, addend = addend, factor
        if op.startswith("vfn"):
            rhs = f"b.neg({rhs})"
        if op.startswith("vfn") != op.endswith(("sac", "sub")):
            addend = f"b.neg({addend})"
        expr = f"b.fma({rhs}, {factor}, {addend})"
    else:
        return None
    return f"writeRoundedVector({expr})"


def vector_expression(name, fields):
    """Select the operand interpretation independently of the computation."""
    op, _, form = name.partition("_")
    binary = {
        "vadd": "add",
        "vsub": "sub",
        "vmul": "mul",
        "vand": "bitAnd",
        "vor": "bitOr",
        "vxor": "bitXor",
        "vmin": "minsi",
        "vminu": "minui",
        "vmax": "maxsi",
        "vmaxu": "maxui",
        "vmseq": "eq",
        "vmslt": "slt",
        "vmsltu": "ult",
    }
    unary = {"vclz": "ctlz", "vctz": "cttz", "vcpop": "ctpop", "vbrev": "bitReverse"}
    if form == "v" and op in unary:
        return f"writeVector(b.{unary[op]}(vectorRead(rs2)))"
    if form not in ("vv", "vx", "vi", "v_v", "v_i", "v_x", "vvm", "vxm", "vim", "mm"):
        return None
    masked = "" if "vm" in fields else ", false"
    lhs = "vectorRead(rs2)"
    if form == "mm":
        lhs, rhs = "vectorMask(rs2)", "vectorMask(rs1)"
    elif "vs1" in fields:
        rhs = "vectorRead(rs1)"
    elif "rs1" in fields:
        rhs = "scalarRead(rs1, vectorType())"
    elif "zimm5" in fields:
        rhs = "b.constant(vectorType(), rs1)"
    elif "zimm6lo" in fields:
        rhs = "b.constant(vectorType(), (field(26,26) << 5) | rs1)"
    elif "simm5" in fields:
        rhs = "b.constant(vectorType(), llvm::SignExtend32<5>(rs1))"
    else:
        return None

    if name == "vadd_vi":
        expr = "addImmediateVector(llvm::SignExtend32<5>(rs1))"
    elif op in binary:
        expr = f"b.{binary[op]}({lhs}, {rhs})"
    elif op in ("vsadd", "vsaddu", "vssub", "vssubu"):
        mode = "Unsigned" if op.endswith("u") else "Signed"
        fn = op[2:5]
        expr = f"b.{fn}({lhs}, {rhs}, Saturation::{mode})"
    elif op in ("vsll", "vsrl", "vsra"):
        fn = {"vsll": "shl", "vsrl": "lshr", "vsra": "ashr"}[op]
        expr = f"b.{fn}({lhs}, b.bitAnd({rhs}, elementWidthMask(vectorType())))"
    elif op in ("vrol", "vror"):
        left = "true" if op == "vrol" else "false"
        expr = f"rotate({lhs}, {rhs}, {left})"
    elif op in ("vmulh", "vmulhu"):
        fn = "mulsiExtended" if op == "vmulh" else "muluiExtended"
        expr = f"b.{fn}({lhs}, {rhs}).getHigh()"
    elif op == "vmulhsu":
        expr = f"highSignedUnsigned({lhs}, {rhs})"
    elif op in ("vdiv", "vdivu", "vrem", "vremu"):
        signed = "false" if op.endswith("u") else "true"
        remainder = "true" if op.startswith("vrem") else "false"
        expr = f"divide({lhs}, {rhs}, {signed}, {remainder})"
    elif op in ("vadc", "vsbc"):
        fn = "addCarry" if op == "vadc" else "subBorrow"
        expr = f"b.{fn}({lhs}, {rhs}, vectorMask())"
    elif op in ("vmadc", "vmsbc"):
        carry = "vectorMask()" if form.endswith("m") else "Value()"
        subtract = "true" if op == "vmsbc" else "false"
        expr = f"carryOut({lhs}, {rhs}, {carry}, {subtract})"
    elif op == "vrsub":
        expr = f"b.sub({rhs}, {lhs})"
    elif op == "vmv":
        expr = rhs
    elif op == "vmerge":
        expr = f"b.select(vectorMask(), {rhs}, {lhs})"
    elif op in ("vmacc", "vmadd", "vnmsac", "vnmsub"):
        factor, addend = lhs, "vectorRead(rd)"
        if op in ("vmadd", "vnmsub"):
            factor, addend = addend, factor
        product = f"b.mul({factor}, {rhs})"
        expr = (
            f"b.sub({addend}, {product})"
            if op.startswith("vn")
            else f"b.add({product}, {addend})"
        )
    elif op in ("vmsgt", "vmsgtu", "vmsle", "vmsleu", "vmsne"):
        cmp = "ult" if op.endswith("u") else "slt"
        expr = f"b.eq({lhs}, {rhs})" if op == "vmsne" else f"b.{cmp}({rhs}, {lhs})"
        if not op.startswith("vmsgt"):
            expr = f"b.bitXor({expr}, b.constant(getMaskType(vectorType()), 1))"
    elif form == "mm" or op == "vandn":
        base = op.removeprefix("vm").removeprefix("v")
        bit = (
            "b.constant(getMaskType(vectorType()), 1)"
            if form == "mm"
            else "b.constant(vectorType(), -1)"
        )
        if base.endswith("n"):
            rhs = f"b.bitXor({rhs}, {bit})"
        fn = {"and": "bitAnd", "or": "bitOr", "xor": "bitXor"}.get(
            base.strip("n").replace("xnor", "xor")
        )
        if not fn:
            return None
        expr = f"b.{fn}({lhs}, {rhs})"
        if base.startswith("n") or base == "xnor":
            expr = f"b.bitXor({expr}, {bit})"
    else:
        return None
    return f"writeVector({expr}{masked})"


def vector_op(name, record):
    """Describe register, CSR and memory dependencies without assuming a SEW."""
    fields = record["variable_fields"]
    opcode = int(record["match"], 0) & 127
    mem = opcode in (7, 39)
    fp = name.startswith(("vf", "vmf")) and not name.startswith("vfirst")
    if name.startswith("vset"):
        avl = "true" if "zimm5" in fields else "false"
        layout = "true" if "rs2" in fields else "false"
        return Expansion(name, f"configureVector({avl}, {layout})")

    if mem and "nf" in fields:
        width = re.search(r"ei?(8|16|32|64)", name)
        if width:
            store = "true" if opcode == 39 else "false"
            return Expansion(name, f"vectorMemory({width[1]}, {store})")
    if fp and (expr := float_vector_expression(name, fields)):
        return Expansion(name, expr, "if (failed(useFloatLanes())) return nullptr;")
    if expr := vector_expression(name, fields):
        return Expansion(name, expr)

    if whole := re.match(r"v(mv|l|s)([1248])r(?:e(8|16|32|64))?", name):
        kind, count, size = whole.groups()
        if kind == "mv":
            return Expansion(name, f"moveGroup({count})")
        store = "true" if kind == "s" else "false"
        return Expansion(name, f"transferGroup({count}, {size or 8}, {store})")
    if mem:
        assert name in ("vlm_v", "vsm_v"), name
        store = "true" if opcode == 39 else "false"
        return Expansion(name, f"transferMask({store})")
    op = Operation(
        name,
        "VTYPE determines element widths and grouping. VSTART is cleared on completion. "
        "A destination input supplies undisturbed lanes and accumulator elements.",
    )
    if "vd" in fields:
        op.arg("old", V, "v(rd)")
        op.returns(V, "arch.getV(rd).getType()", "b.store(arch.getV(rd), {})")
    elif name == "vfmv_f_s":
        op.returns(F, "arch.getF(rd).getType()", "b.store(arch.getF(rd), {})")
    elif "rd" in fields:
        op.returns(X, "word", "writeX({})")
    if "vs2" in fields:
        op.arg("vs2", V, "v(rs2)")
    if "vs2x8" in fields:
        op.arg("vs2", V, "v(rs2 & 24)")
        op.arg("column", "RISCV_Field<0, 7>", "b.getI8IntegerAttr(field(22,20))")
    if "vs1" in fields:
        op.arg("vs1", V, "v(rs1)")
    if "fs1" in fields or ("rs1" in fields and fp):
        op.arg("scalar", F, "f(rs1)")
    elif "rs1" in fields:
        op.arg("scalar", X, "x(rs1)")
    if "simm5" in fields:
        op.arg("immediate", X, "imm(llvm::SignExtend32<5>(rs1))")
    if "zimm5" in fields:
        op.arg("immediate", X, "imm(rs1)")
    if "zimm6lo" in fields:
        op.arg("immediate", X, "imm((field(26,26) << 5) | rs1)")
    if name.endswith(("_vvm", "_vxm", "_vim", "_vfm")):
        op.arg("carry" if "merge" not in name else "selector", V, "v(0)")
    op.control("length", 0xC20)
    op.control("vtype", 0xC21)
    op.control("start", 8, UPDATE)
    if fp and not name.startswith(("vfmv", "vfmerge", "vfslide", "vfsgnj", "vfclass")):
        if (
            not name.startswith(("vmf", "vfmin", "vfmax", "vfredmin", "vfredmax"))
            and "_rtz_" not in name
            and "_rod_" not in name
        ):
            op.control("rounding", 2)
        op.control("exceptions", 1, UPDATE)
    if name.startswith(("vsmul", "vnclip")):
        op.control("saturation", 9, UPDATE)
    if name.startswith(("vaadd", "vasub", "vsmul", "vssrl", "vssra", "vnclip")):
        op.control("rounding", 10)
    op.optional_mask = "vm" in fields
    return op


def parse_set(parser, value, choices):
    selected = set(filter(None, value.split(",")))
    for unknown in sorted(selected.difference(choices)):
        parser.error(f"unknown decoder selection '{unknown}'")
    return selected


def register_mask(fields):
    """RV32E and RV64E reserve the high bit of each full integer register."""
    mask = 0
    for operand in fields:
        if not operand.startswith(
            ("rd", "rs1", "rs2", "rs3", "c_rs1", "c_rs2", "p_rd", "p_rs")
        ):
            continue
        high, low = (31, 27) if operand == "rs3" else arg_lut[operand]
        if high - low == 4 or (high - low == 3 and operand.endswith(("_e", "_p"))):
            mask |= 1 << high
    return mask


def emit_shard(source, operations, directory):
    group = source.stem
    with (directory / f"{group}.td").open("w", encoding="utf-8") as td:
        print(HEADER, file=td)
        print('include "bir/Architecture/RISCV/IL/RISCVBase.td"', file=td)
        for op in operations:
            op.emit_ods(td)
    with source.open("w", encoding="utf-8") as out:
        print(HEADER, file=out)
        if not operations:
            return
        print('#include "RISCVLift.h"', file=out)
        prefix = "bir/Architecture/RISCV/IL/" + group + "Ops"
        for suffix in ("h", "cpp"):
            print(f'#define GET_OP_CLASSES\n#include "{prefix}.{suffix}.inc"', file=out)
        for op in operations:
            if isinstance(op, Operation) and op.returns_control:
                print(
                    f"bir::ControlFlow bir::riscv::{op.cpp_name}::getControlFlow() {{ return ControlFlow::getReturn(); }}",
                    file=out,
                )
        print(
            f"""
namespace bir::riscv {{
void register{group}(DialectRegistry &registry) {{
  registry.addOperations<
#define GET_OP_LIST
#include "{prefix}.cpp.inc"
      >();
}}
namespace {{
struct {group}Lifter : LifterBase {{
  using LifterBase::LifterBase;
  Instruction *lift() {{
    switch (inst.opcode) {{""",
            file=out,
        )
        for op in operations:
            print(f"    case Opcode::{op.name.upper()}: {{", file=out)
            if op.setup:
                print(f"      {op.setup}", file=out)
            print(f"      return {op.build()};\n    }}", file=out)
        print(
            f"""    default:
      llvm_unreachable("unexpected instruction in {group}");
    }}
  }}
}};
}} // namespace

Instruction *lift{group}(const RISCV::DecodedInstruction &inst, OpBuilder &b, VectorType lanes) {{
  return {group}Lifter(inst, b, lanes).lift();
}}
}} // namespace bir::riscv""",
            file=out,
        )


def generate(output, directory, sources, bases, extensions):
    # Keep identifiers for the handwritten base lifter stable in reduced builds.
    opcodes = set()
    groups = defaultdict(list)
    operations = {}
    widths = sorted({int(base[2:4]) for base in bases})

    def add(width, features, name, record, op=None, alias=None):
        identifier = op.name if op else (alias or name)
        opcodes.add(identifier.upper())
        if width not in widths:
            return
        mask = int(record["mask"], 0)
        match = int(record["match"], 0)
        fields = record["variable_fields"]
        if name.startswith("fence"):
            fields = []
        if name.startswith(("vf", "fli_")) and name != "vfirst_m":
            fields = [f for f in fields if f not in ("rs1", "rd")]
        if op:
            previous = operations.setdefault(op.name, op)
            if previous != op:
                raise ValueError(f"inconsistent operand definitions for {op.name}")
        groups[width, features].append(
            (name, mask, match, register_mask(fields), identifier)
        )

    for width in (32, 64):
        for source in BASE_SOURCES:
            prefix = "unratified/" if source == "zilx" else ""
            records = create_inst_dict(
                [f"{prefix}rv_{source}", f"{prefix}rv{width}_{source}"]
            )
            if not records:
                raise ValueError(f"missing RV{width} {source} definitions")
            for name, record in records.items():
                name = name.removesuffix("_rv32")
                opcodes.add(name.upper())
                feature = source
                if source == "c":
                    feature = "zca"
                elif source == "m" and name.startswith("mul"):
                    feature = "zmmul"
                if feature == "i" or feature in extensions:
                    add(width, () if feature == "i" else (feature,), name, record)

    opcodes.update(("BEQI", "BNEI"))
    for width in widths:
        for source in ("zibi", "zbp", "zabhlrsc", "p"):
            if source not in extensions:
                continue
            for file in ("rv_" + source, f"rv{width}_{source}"):
                for name, record in create_inst_dict(["unratified/" + file]).items():
                    name = name.removesuffix("_rv32")
                    if source == "zibi":
                        op = None
                    elif source == "zabhlrsc":
                        op = atomic_op(name, width)
                    elif source == "zbp":
                        op = scalar_crypto_op(name, record)
                        assert op is not None, name
                    elif name in (
                        "clz",
                        "clzw",
                        "sext_b",
                        "sext_h",
                        "sh1add",
                        "min",
                        "minu",
                        "max",
                        "maxu",
                        "pack",
                    ):
                        op = scalar_crypto_op(name, record)
                    else:
                        op = packed_op(name, record)
                    add(width, (source,), name, record, op)

    for width in widths:
        for source in SYSTEM_SOURCES:
            for name, record in create_inst_dict(
                [f"rv_{source}", f"rv{width}_{source}"]
            ).items():
                features = tuple(source.split("_"))
                if source == "system":
                    features = ()
                elif source == "zicbo":
                    features = (
                        "zicbop"
                        if name.startswith("prefetch")
                        else "zicboz"
                        if name == "cbo_zero"
                        else "zicbom",
                    )
                elif source.startswith("c_"):
                    features = ("zca", features[1])
                if source == "system" and source not in extensions:
                    continue
                if not set(features).issubset(extensions):
                    continue
                if source == "zicntr":
                    add(width, features, name, record, alias="csrrs")
                else:
                    add(width, features, name, record, system_op(name, record))
        if "zihintpause" in extensions:
            record = create_inst_dict(["rv_i"], include_pseudo_ops=["pause"])["pause"]
            add(width, ("zihintpause",), "pause", record, system_op("pause", record))

    # Floating-point register and integer-register variants share the
    # computational encodings. Moves and memory transfers require the F file.
    inx = {"f": "zfinx", "d": "zdinx", "zfh": "zhinx", "zfhmin": "zhinxmin"}
    for width in widths:
        for source in FLOAT_SOURCES:
            features = {"c_f": ("zcf",), "c_d": ("zcd",)}.get(
                source, tuple(source.split("_"))
            )
            for name, record in create_inst_dict(
                [f"rv_{source}", f"rv{width}_{source}"]
            ).items():
                if name in FLOAT_CSR:
                    if source in extensions:
                        add(width, features, name, record, alias=FLOAT_CSR[name])
                    continue
                op = float_op(name, record)
                if set(features).issubset(extensions):
                    add(width, features, name, record, op)
                if isinstance(op, Expansion) or name.startswith("fmv"):
                    continue
                if not all(f in inx for f in features):
                    continue
                other = tuple(inx[f] for f in features)
                if not set(other).issubset(extensions):
                    continue
                # Zdinx uses even/odd X-register pairs on RV32. Only
                # double-precision operands require an even index.
                fields = [
                    f.replace("fs", "rs").replace("fd", "rd")
                    for f in record["variable_fields"]
                ]
                mask = int(record["mask"], 0)
                if width == 32:
                    for original in record["variable_fields"]:
                        if (
                            original == "fd"
                            and name.split("_")[1] == "d"
                            or original.startswith("fs")
                            and name.endswith("_d")
                        ):
                            mask |= 1 << arg_lut[original][1]
                add(
                    width,
                    other,
                    name,
                    dict(record, mask=hex(mask), variable_fields=fields),
                    op,
                )

    for width in (32, 64):
        for source in BIT_SOURCES:
            for name, record in create_inst_dict(
                [f"rv_{source}", f"rv{width}_{source}"]
            ).items():
                name = name.removesuffix("_rv32")
                op = scalar_crypto_op(name, record)
                if op is None:
                    opcodes.add(name.upper())
                if source not in extensions:
                    continue
                features = (source,)
                if source == "zcb":
                    if name == "c_mul":
                        features += ("zmmul",)
                    if name in ("c_sext_b", "c_sext_h", "c_zext_h"):
                        features += ("zbb",)
                    if name == "c_zext_w":
                        features += ("zba",)
                add(width, features, name, record, op)

    for width in widths:
        for source in ATOMIC_SOURCES:
            for name, record in create_inst_dict(
                [f"rv_{source}", f"rv{width}_{source}"]
            ).items():
                features = tuple(source.split("_"))
                if source == "a":
                    features = (
                        ("zalrsc",) if name.startswith(("lr_", "sc_")) else ("zaamo",)
                    )
                if not set(features).issubset(extensions):
                    continue
                op = atomic_op(name, width)
                if op.name.endswith("_pair"):
                    # Odd starting registers are reserved for double-XLEN CAS.
                    record = dict(
                        record, mask=hex(int(record["mask"], 0) | 1 << 7 | 1 << 20)
                    )
                add(width, features, name, record, op)

    for source in VECTOR_DRAFTS:
        if source not in extensions:
            continue
        for name, record in create_inst_dict(["unratified/rv_" + source]).items():
            op = (
                tile_op(name, record)
                if source.startswith("zvt")
                else vector_op(name, record)
            )
            for width in widths:
                add(width, (source,), name, record, op)

    zvkb = create_inst_dict(["rv_zvkn"]).keys()
    for source in VECTOR_SOURCES:
        for name, record in create_inst_dict(["rv_" + source]).items():
            feature = source
            if source == "v":
                feature = "zve32x"
                if name.startswith(("vf", "vmf")) and not name.startswith("vfirst"):
                    feature = "zve32f"
                if re.match(r"v[ls].*e(i)?64", name) or name.endswith("_vf8"):
                    feature = "zve64x"
            if source == "zvbb" and name in zvkb:
                feature = "zvkb"
            if feature not in extensions:
                continue
            op = vector_op(name, record)
            whole = re.match(r"v(mv|l|s)([248])r", name)
            if whole:
                # The low log2(NREG) bits must be zero, for both source
                # and destination in the whole-register move forms.
                low = int(whole[2]) - 1
                mask = int(record["mask"], 0) | low << 7
                if whole[1] == "mv":
                    mask |= low << 20
                record = dict(record, mask=hex(mask))
            for width in widths:
                if width == 32 and "ei64" in name:
                    continue
                add(width, (feature,), name, record, op)

    # Partition by operation count as in MLIR's shardOpDefinitions. All
    # encodings of the same operation must dispatch to the same shard.
    directory.mkdir(parents=True, exist_ok=True)
    ops = sorted(operations.values(), key=lambda op: op.name)
    size, extra = divmod(len(ops), len(sources))
    callbacks = {}
    shards = []
    start = 0
    for index, source in enumerate(sources):
        end = start + size + (index < extra)
        shard = ops[start:end]
        source.parent.mkdir(parents=True, exist_ok=True)
        emit_shard(source, shard, directory)
        if shard:
            shards.append(source.stem)
            for op in shard:
                callbacks[op.name] = f", &riscv::lift{source.stem}"
        start = end

    print(HEADER, file=output)
    print("#ifdef GET_RISCV_OPCODES\n#undef GET_RISCV_OPCODES", file=output)
    print("enum class ExceptionCode : uint8_t {", file=output)
    for code, name in causes:
        print(f"  {name.upper().replace(' ', '_')} = {code},", file=output)
    print("};", file=output)
    print("enum class Opcode : uint16_t {", file=output)
    for opcode in sorted(opcodes):
        print(f"  {opcode},", file=output)
    print("};", file=output)
    for group in shards:
        print(f"void register{group}(DialectRegistry &);", file=output)
        print(
            f"Instruction *lift{group}(const RISCV::DecodedInstruction &, OpBuilder &, VectorType);",
            file=output,
        )
    print(
        "#endif\n#ifdef GET_RISCV_REGISTRATIONS\n#undef GET_RISCV_REGISTRATIONS",
        file=output,
    )
    for group in shards:
        print(f"riscv::register{group}(registry);", file=output)
    print("#endif", file=output)
    print("#ifdef GET_RISCV_EXTENSION_OPS\n#undef GET_RISCV_EXTENSION_OPS", file=output)
    for group in shards:
        print(
            f'#define GET_OP_CLASSES\n#include "bir/Architecture/RISCV/IL/{group}Ops.h.inc"',
            file=output,
        )
    print("#endif", file=output)

    # Constraints that cannot be represented by fixed mask bits.
    print("#ifdef GET_RISCV_CHECKS\n#undef GET_RISCV_CHECKS", file=output)
    constraints = {
        (
            "CM_PUSH",
            "CM_POP",
            "CM_POPRET",
            "CM_POPRETZ",
        ): "list >= 4 && (!embedded || list <= 6)",
        ("CM_MVSA01",): "first != second && (!embedded || (first < 2 && second < 2))",
        ("CM_MVA01S",): "!embedded || (first < 2 && second < 2)",
        ("C_LDSP_PAIR",): "firstReg != 0 && (!embedded || firstReg < 16)",
        ("C_SDSP_PAIR",): "!embedded || ((bits >> 2) & 31) < 16",
        ("AES64KS1I",): "((bits >> 20) & 15) <= 10",
        ("SSRDP",): "firstReg != 0",
    }
    for names, check in constraints.items():
        enabled = sorted(opcodes.intersection(names))
        for name in enabled:
            print(f"case Opcode::{name}:", file=output)
        if enabled:
            print(f"  return {check};", file=output)
    print("#endif", file=output)
    print("#ifdef GET_RISCV_DECODER\n#undef GET_RISCV_DECODER", file=output)
    for width in sorted(widths):
        selected = [base for base in sorted(bases) if base.startswith(f"rv{width}")]
        test = f"isa.getXLen() == {width}"
        if len(selected) == 1:
            test += f" && isa.hasExtension(Extension::{selected[0][-1].upper()})"
        print(f"if ({test}) {{", file=output)
        print("  available = true;", file=output)
        for (xlen, features), entries in sorted(groups.items()):
            if xlen != width:
                continue
            if features:
                test = " && ".join(
                    f"isa.hasExtension(Extension::{f.capitalize()})" for f in features
                )
                print(f"  if ({test})", file=output)
            print("  {", file=output)
            for name, mask, match, reserved, identifier in sorted(entries):
                callback = callbacks.get(identifier, "")
                print(
                    f'    add(Opcode::{identifier.upper()}, "{name.replace("_", ".")}", '
                    f"{mask:#010x}, {match:#010x}, {reserved:#010x}{callback});",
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
    parser.add_argument(
        "--dependencies",
        type=Path,
        required=True,
        help="extension prerequisites emitted by bir-tblgen",
    )
    parser.add_argument("--sources", type=Path, nargs="+", required=True)
    parser.add_argument("-o", type=Path, required=True)
    args = parser.parse_args()
    bases = parse_set(parser, args.bases, BASES)
    if not bases:
        parser.error("select at least one base ISA")
    dependencies = {"system": []}
    for line in args.dependencies.read_text().splitlines():
        name, *implied = line.split()
        dependencies[name] = implied
    extensions = (
        set(dependencies)
        if args.extensions == "all"
        else parse_set(parser, args.extensions, dependencies)
    )
    worklist = list(extensions)
    while worklist:
        for implied in dependencies[worklist.pop()]:
            if implied not in extensions:
                extensions.add(implied)
                worklist.append(implied)
    if {"c", "d"} <= extensions:
        extensions.add("zcd")
    if "f" in extensions and extensions.intersection(("c", "zce")):
        extensions.add("zcf")
    with args.o.open("w", encoding="utf-8") as output:
        generate(output, args.o.parent / "IL", args.sources, bases, extensions)


if __name__ == "__main__":
    main()
