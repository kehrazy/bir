# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

import os
import sys

import lit.formats
import lit.Test
import lit.util


class BIRTest(lit.formats.ShTest):
    def execute(self, test, litConfig):
        if not test.getSourcePath().endswith(".test"):
            return super().execute(test, litConfig)
        if litConfig.noExecute:
            return lit.Test.PASS, ""
        config = test.config
        os.makedirs(config.test_exec_root, exist_ok=True)
        env = dict(config.environment)
        env["PYTHONPATH"] = os.pathsep.join(
            [
                os.path.join(config.bir_src_root, "python"),
                config.bir_tools_dir,
            ]
        )
        env["PATH"] = os.pathsep.join(
            [config.bir_tools_dir, config.llvm_tools_dir, os.environ["PATH"]]
        )
        env["BIR_INCLUDE_DIR"] = os.path.join(config.bir_src_root, "include")
        env["MLIR_INCLUDE_DIR"] = os.path.join(config.mlir_src_root, "include")
        if "LLVM_PROFILE_FILE" in os.environ:
            env["LLVM_PROFILE_FILE"] = os.environ["LLVM_PROFILE_FILE"]
        if litConfig.params.get("bless") == "1":
            env["BIR_BLESS"] = "1"
        cmd = [sys.executable, "-B", "-m", "bir.testing", test.getSourcePath()]
        try:
            out, err, status = lit.util.executeCommand(
                cmd, env=env, timeout=litConfig.maxIndividualTestTime or 0
            )
        except lit.util.ExecuteCommandTimeoutException as exc:
            return lit.Test.TIMEOUT, str(exc)
        return (lit.Test.FAIL if status else lit.Test.PASS), out + err
