# This file is licensed under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Generate XED's decoder tables. The cc_library compiles all of the C code."""

def _xed_tables_impl(ctx):
    headers = ctx.actions.declare_directory("xed-include")
    sources = ctx.actions.declare_directory("xed-src")
    ctx.actions.run_shell(
        inputs = ctx.files.srcs,
        outputs = [headers, sources],
        arguments = [ctx.file.mfile.path, headers.path, sources.path],
        mnemonic = "GenXEDTables",
        use_default_shell_env = True,
        command = """
set -eu
mfile="$PWD/$1"
headers="$PWD/$2"
sources="$PWD/$3"
mkdir -p "$headers" "$sources"
cd "$(dirname "$headers")"
export PYTHONHASHSEED=0 PYTHONDONTWRITEBYTECODE=1
# XED's just-gen calls cexit(1) immediately after successful generation.
if ! python3 "$mfile" --no-encoder --verbose=1 just-gen > gen.log 2>&1; then
    grep -q 'STOPPING.*after DECODE/ENCODE GENERATORS' gen.log || { cat gen.log; exit 1; }
fi
cp obj/*.c "$sources"
cp obj/*.h "$headers"
cp -R obj/include-private "$headers"
""",
    )
    return [
        DefaultInfo(files = depset([headers])),
        OutputGroupInfo(sources = depset([sources])),
    ]

xed_tables = rule(
    implementation = _xed_tables_impl,
    attrs = {
        "mfile": attr.label(allow_single_file = True, mandatory = True),
        "srcs": attr.label_list(allow_files = True),
    },
)
