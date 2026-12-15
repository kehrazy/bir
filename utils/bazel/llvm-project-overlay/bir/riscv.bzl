# This file is licensed under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Generate only the requested RISC-V decoder tables."""

load("@bazel_skylib//rules:common_settings.bzl", "BuildSettingInfo")

def _riscv_decoder_impl(ctx):
    args = ctx.actions.args()
    args.add(ctx.file.generator)
    args.add("--bases=" + ",".join(ctx.attr.bases[BuildSettingInfo].value))
    args.add("--extensions=" + ",".join(ctx.attr.extensions[BuildSettingInfo].value))
    args.add("--dependencies", ctx.file.dependencies)
    args.add("-o", ctx.outputs.out)
    args.add_all("--sources", ctx.outputs.sources)
    ctx.actions.run_shell(
        inputs = [ctx.file.generator, ctx.file.dependencies] + ctx.files.opcodes,
        outputs = [ctx.outputs.out] + ctx.outputs.operations + ctx.outputs.sources,
        arguments = [args],
        mnemonic = "GenRISCVDecoder",
        use_default_shell_env = True,
        command = 'python3 -B "$@"',
    )

riscv_decoder = rule(
    implementation = _riscv_decoder_impl,
    attrs = {
        "bases": attr.label(providers = [BuildSettingInfo], mandatory = True),
        "dependencies": attr.label(allow_single_file = True, mandatory = True),
        "extensions": attr.label(providers = [BuildSettingInfo], mandatory = True),
        "generator": attr.label(allow_single_file = True, mandatory = True),
        "opcodes": attr.label(mandatory = True),
        "operations": attr.output_list(mandatory = True),
        "out": attr.output(mandatory = True),
        "sources": attr.output_list(mandatory = True, allow_empty = False),
    },
)
