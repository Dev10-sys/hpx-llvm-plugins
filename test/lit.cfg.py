# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import os
import subprocess
import sys

import lit.formats

config.name = "hpx-llvm-plugins"
# lit's own shell, the only one there is since LLVM 24
config.test_format = lit.formats.ShTest()
config.suffixes = [".ll", ".cpp"]
config.excludes = ["Inputs", "hpx", "package"]
config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = config.binary_dir

tools = config.llvm_tools_dir
plugin = config.task_size_plugin


def has_option(tool, option):
    result = subprocess.run([tool, "--help"], capture_output=True, text=True)
    return option in result.stdout


# Whether clang can build a program that counts what it runs, which needs the
# profile library of compiler-rt
def can_count():
    program = os.path.join(config.binary_dir, "can_count.out")
    result = subprocess.run(
        [config.clangxx, f"--target={test_target}", "-fprofile-instr-generate",
         "-x", "c++", "-", "-o", program],
        input="int main() {}\n", capture_output=True, text=True)
    return result.returncode == 0


# A plugin built with sanitizers needs their runtime preloaded into clang and
# opt, which are not built with them (see the sanitizers job of the CI)
for name in ("LD_PRELOAD", "ASAN_OPTIONS", "UBSAN_OPTIONS"):
    if name in os.environ:
        config.environment[name] = os.environ[name]

# Passing an option to a plugin by its name, new in LLVM 24
if has_option(f"{tools}/opt", "-plugin-arg="):
    config.available_features.add("opt-plugin-arg")
if has_option(config.clangxx, "-fpass-plugin-arg="):
    config.available_features.add("clang-plugin-arg")

# The tests are written for the costs of x86-64. They build for it with the
# operating system of the host, whose headers and libraries they use, and run
# what they build: on macOS on Apple silicon with Rosetta. A Linux or Windows
# host that can't run x86-64 code builds for itself.
host_arch, host_rest = config.host_triple.split("-", 1)
if host_arch in ("x86_64", "amd64") or "darwin" in host_rest:
    test_target = f"x86_64-{host_rest}"
else:
    test_target = config.host_triple
config.substitutions.append(("%target", test_target))

if can_count():
    config.available_features.add("profile")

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
config.substitutions.append(("%llvm-profdata", f"{tools}/llvm-profdata"))
# the Python lit runs with, for the scripts that write test inputs
config.substitutions.append(("%{python}", f'"{sys.executable}"'))
