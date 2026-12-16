# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Run one .test in a private workspace with original traceback locations."""

import builtins
import os
import sys
from functools import partial
import tempfile
from pathlib import Path

import bir
from bir.testing import compile, lift, parse, tools


def unpack(test):
    files = {}
    lines = test.read_text().splitlines(keepends=True)
    for i, line in enumerate(lines):
        if line.rstrip("\n") == "---":
            break
        if line.startswith("//# file:"):
            path = Path(line.removeprefix("//# file:").strip())
            if (
                path.is_absolute()
                or ".." in path.parts
                or path in files
                or not path.name
            ):
                raise ValueError(f"{test}:{i + 1}: invalid virtual file {path}")
            files[path] = []
        elif files:
            files[path].append(line)
        elif line.strip():
            raise ValueError(f"{test}:{i + 1}: expected //# file: or ---")
    else:
        raise ValueError(f"{test}: missing --- before Python")

    for path, contents in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("".join(contents))
    code = "\n" * (i + 1) + "".join(lines[i + 1 :])
    if not code.strip():
        raise ValueError(f"{test}: missing Python test body")
    return builtins.compile(code, str(test), "exec")


def run(test):
    if not __debug__:
        raise RuntimeError("BIR tests require Python assertions")
    previous = Path.cwd()
    with tempfile.TemporaryDirectory() as tmp:
        try:
            os.chdir(tmp)
            sys.path.insert(0, str(test.parent / "Inputs"))
            exec(
                unpack(test),
                {
                    "__name__": "__main__",
                    "__file__": str(test),
                    "bir": bir,
                    "compile": compile,
                    "lift": lift,
                    "parse": parse,
                    "inputs": test.parent / "Inputs",
                    "bir_lift": tools.bir_lift,
                    "opt": tools.opt,
                    "tblgen": tools.tblgen,
                    "filecheck": tools.filecheck,
                    "snapshot": partial(tools.snapshot, test),
                },
            )
        finally:
            sys.path.pop(0)
            os.chdir(previous)


if __name__ == "__main__":
    run(Path(sys.argv[1]).absolute())
