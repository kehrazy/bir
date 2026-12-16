# -*- Python -*-

import os
import sys

import lit.formats
from lit.llvm import llvm_config
from lit.llvm.subst import ToolSubst

config.name = "BIR"
sys.path.insert(0, os.path.dirname(__file__))
from bir_format import BIRTest

config.test_format = BIRTest()
config.suffixes = [".bir", ".hex", ".td", ".test"]
config.excludes = ["Inputs", "lib"]
config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = os.path.join(config.bir_obj_root, "test")

# Bazel gives each Python test just the native extension and its fixtures.
if lit_config.params.get("bindings_only") != "1":
    llvm_config.use_default_substitutions()
    llvm_config.with_environment("PATH", config.llvm_tools_dir, append_path=True)
    llvm_config.add_tool_substitutions(
        [
            "bir-lift",
            "bir-opt",
            ToolSubst(
                "bir-tblgen",
                extra_args=[
                    "-I", os.path.join(config.bir_src_root, "include"),
                    "-I", os.path.join(config.mlir_src_root, "include"),
                ],
            )
        ],
        [config.bir_tools_dir],
    )
