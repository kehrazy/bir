# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Run one .test in a private workspace with original traceback locations."""

import builtins
import difflib
import os
import sys
import tempfile
from functools import partial
from pathlib import Path

import bir
from bir.testing import compile, lift, parse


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
    previous_path = sys.path.copy()
    with tempfile.TemporaryDirectory() as tmp:
        try:
            os.chdir(tmp)
            sys.path.insert(0, str(test.parent / "Inputs"))
            exec(  # noqa: S102 - the test body is Python source
                unpack(test),
                {
                    "__name__": "__main__",
                    "__file__": str(test),
                    "bir": bir,
                    "compile": compile,
                    "lift": lift,
                    "parse": parse,
                    "inputs": test.parent / "Inputs",
                    "snapshot": partial(snapshot, test),
                },
            )
        finally:
            sys.path[:] = previous_path
            os.chdir(previous)


if __name__ == "__main__":
    run(Path(sys.argv[1]).absolute())
