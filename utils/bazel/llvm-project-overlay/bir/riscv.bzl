# This file is licensed under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Generate only the requested RISC-V decoder tables."""

load("@bazel_skylib//rules:common_settings.bzl", "BuildSettingInfo")

def _riscv_decoder_impl(ctx):
    ctx.actions.run_shell(
        inputs = [ctx.file.generator, ctx.file.dependencies] + ctx.files.opcodes,
        outputs = [ctx.outputs.out] + ctx.outputs.operations + ctx.outputs.sources,
        arguments = [
            ctx.file.generator.path,
            ",".join(ctx.attr.bases[BuildSettingInfo].value),
            ",".join(ctx.attr.extensions[BuildSettingInfo].value),
            ctx.outputs.out.path,
            ctx.file.dependencies.path,
            ctx.outputs.sources[0].dirname,
        ],
        mnemonic = "GenRISCVDecoder",
        use_default_shell_env = True,
        command = 'python3 -B "$1" --bases="$2" --extensions="$3" -o "$4" --dependencies="$5" --source-dir="$6"',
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
