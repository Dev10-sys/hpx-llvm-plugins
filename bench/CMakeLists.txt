# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Run it pinned to one core, for instance taskset -c 2 bench/estimate_accuracy.
add_executable(estimate_accuracy estimate_accuracy.cpp)
target_include_directories(
  estimate_accuracy PRIVATE ${PROJECT_SOURCE_DIR}/test/task_size/Inputs
)
set_target_properties(estimate_accuracy PROPERTIES CXX_STANDARD 20)
target_compile_options(
  estimate_accuracy PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
)
add_dependencies(estimate_accuracy hpx_task_size)
set_source_files_properties(
  estimate_accuracy.cpp PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
)
