# -*- Python -*-

import os

import lit.formats
from lit.llvm import llvm_config
from lit.llvm.subst import ToolSubst

config.name = "BIR"
config.test_format = lit.formats.ShTest()
config.suffixes = [".bir", ".hex", ".td"]
config.excludes = ["Inputs", "lib"]
config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = os.path.join(config.bir_obj_root, "test")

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
