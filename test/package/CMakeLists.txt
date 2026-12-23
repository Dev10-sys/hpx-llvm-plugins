# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# A project that uses the installed plugin through find_package, built apart
# from the plugin (see the CI).
cmake_minimum_required(VERSION 3.20)

project(use_hpx_llvm_plugins CXX)

find_package(HPX REQUIRED)
find_package(HPXLLVMPlugins 0.1 REQUIRED)

add_executable(use_package use_package.cpp)
target_link_libraries(use_package PRIVATE HPX::hpx HPXLLVMPlugins::task_size)
set_target_properties(use_package PROPERTIES CXX_STANDARD 20)
