# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import os

import lit.formats

config.name = "hpx-llvm-plugins"
config.test_format = lit.formats.ShTest(execute_external=False)
config.suffixes = [".ll", ".cpp"]
config.excludes = ["Inputs", "hpx"]
config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = config.binary_dir

tools = config.llvm_tools_dir
plugin = config.task_size_plugin

config.substitutions.append(
    ("%opt", f"{tools}/opt -load-pass-plugin={plugin}"))
config.substitutions.append(
    ("%clangxx", f"{config.clangxx} -fpass-plugin={plugin}"))
config.substitutions.append(("%plain_clangxx", config.clangxx))
config.substitutions.append(("%plugin", plugin))
config.substitutions.append(("%inputs",
    os.path.join(config.test_source_root, "task_size", "Inputs")))
config.substitutions.append(("FileCheck", f"{tools}/FileCheck"))
config.substitutions.append(("%not", f"{tools}/not"))
config.substitutions.append(("%llvm-nm", f"{tools}/llvm-nm"))
config.substitutions.append(("%llvm-dis", f"{tools}/llvm-dis"))
