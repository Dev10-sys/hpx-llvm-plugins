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

# Run it with one thread per core, for instance bench/inferred_task_loops
# --hpx:threads=8.
find_package(HPX CONFIG QUIET)
if(HPX_FOUND)
  add_executable(inferred_task_loops inferred_task_loops.cpp)
  target_link_libraries(inferred_task_loops PRIVATE HPX::hpx)
  target_include_directories(
    inferred_task_loops PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  set_target_properties(
    inferred_task_loops
    PROPERTIES CXX_STANDARD 20
               CXX_VISIBILITY_PRESET default
               VISIBILITY_INLINES_HIDDEN OFF
  )
  target_compile_options(
    inferred_task_loops PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  add_dependencies(inferred_task_loops hpx_task_size)
  set_source_files_properties(
    inferred_task_loops.cpp PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
  )

  # HPX's algorithms with hpx::execution::par, without and with the plugin
  add_executable(algorithms_par algorithms_par.cpp)
  add_executable(algorithms_par_plugin algorithms_par.cpp)
  foreach(target algorithms_par algorithms_par_plugin)
    target_link_libraries(${target} PRIVATE HPX::hpx)
    set_target_properties(
      ${target}
      PROPERTIES CXX_STANDARD 20
                 CXX_VISIBILITY_PRESET default
                 VISIBILITY_INLINES_HIDDEN OFF
    )
  endforeach()
  target_compile_definitions(
    algorithms_par_plugin PRIVATE HPX_COMPILER_ANNOTATIONS
  )
  target_compile_options(
    algorithms_par_plugin PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  add_dependencies(algorithms_par_plugin hpx_task_size)
  set_source_files_properties(
    algorithms_par.cpp PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
  )
else()
  message(STATUS "HPX not found (set HPX_DIR): skipping the loop benchmarks")
endif()
