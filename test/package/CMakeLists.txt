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

# A program compiled with the profile of its own run
add_executable(count_iterations use_profile.cpp)
target_link_libraries(
  count_iterations PRIVATE HPX::hpx HPXLLVMPlugins::count_iterations
)
set_target_properties(count_iterations PROPERTIES CXX_STANDARD 20)

file(REAL_PATH "${CMAKE_CXX_COMPILER}" clang)
get_filename_component(clang_dir "${clang}" DIRECTORY)
find_program(
  LLVM_PROFDATA
  NAMES llvm-profdata
  HINTS "${clang_dir}" REQUIRED
)
set(profile ${CMAKE_CURRENT_BINARY_DIR}/use_profile.profdata)
add_custom_command(
  OUTPUT ${profile}
  COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${profile}.raw
          $<TARGET_FILE:count_iterations> count
  COMMAND ${LLVM_PROFDATA} merge ${profile}.raw -o ${profile}
  DEPENDS count_iterations
  VERBATIM
)
add_custom_target(run_count_iterations DEPENDS ${profile})

add_executable(use_profile use_profile.cpp)
add_dependencies(use_profile run_count_iterations)
target_link_libraries(use_profile PRIVATE HPX::hpx HPXLLVMPlugins::task_size)
target_compile_options(use_profile PRIVATE -fprofile-instr-use=${profile})
set_target_properties(use_profile PROPERTIES CXX_STANDARD 20)
