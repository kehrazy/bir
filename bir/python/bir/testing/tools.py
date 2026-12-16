# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Driver and textual contracts used by BIR tests."""

import difflib
import os
import subprocess
from pathlib import Path


def run(tool, *args, stdin="", fail=False, merge=False):
    """Run a driver. A crash never satisfies an expected failure."""
    result = subprocess.run(
        [tool, *args],
        input=stdin,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT if merge else subprocess.PIPE,
    )
    if result.returncode < 0 or bool(result.returncode) != fail:
        raise AssertionError(
            f"{result.args} exited with {result.returncode}\n"
            f"{result.stderr or ''}{result.stdout}"
        )
    return result.stdout


def opt(*args, **kwargs):
    return run("bir-opt", *args, **kwargs)


def bir_lift(*args, **kwargs):
    return run("bir-lift", *args, **kwargs)


def tblgen(*args, **kwargs):
    return run(
        "bir-tblgen",
        "-I",
        os.environ["BIR_INCLUDE_DIR"],
        "-I",
        os.environ["MLIR_INCLUDE_DIR"],
        *args,
        **kwargs,
    )


def filecheck(output, filename, *options):
    """Check selected parts of a textual contract against the virtual source."""
    run("FileCheck", filename, *options, stdin=output)


def snapshot(test, output, suffix="il"):
    """Keep expected text next to its input, outside the private workspace."""
    if Path(suffix).name != suffix or not suffix:
        raise ValueError(f"invalid snapshot suffix {suffix!r}")
    path = test.with_suffix("." + suffix)
    if os.environ.get("BIR_BLESS") == "1":
        path.write_text(output)
        return
    expected = path.read_text()
    if output != expected:
        diff = difflib.unified_diff(
            expected.splitlines(keepends=True),
            output.splitlines(keepends=True),
            fromfile=str(path),
            tofile="actual",
        )
        raise AssertionError("".join(diff))
