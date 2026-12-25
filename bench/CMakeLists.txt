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
  target_include_directories(
    algorithms_par_plugin PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  target_compile_options(
    algorithms_par_plugin PRIVATE "SHELL:-include hpx/compiler/task_timing.hpp"
                                  -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  add_dependencies(algorithms_par_plugin hpx_task_size)
  set_source_files_properties(
    algorithms_par.cpp PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
  )

  # Loops whose body loops over a length known only at run time, without the
  # plugin and with the plugin and the profile of a run
  add_executable(counted_loops counted_loops.cpp)
  add_executable(counted_loops_count counted_loops.cpp)
  add_executable(counted_loops_profile counted_loops.cpp)
  foreach(target counted_loops counted_loops_count counted_loops_profile)
    target_link_libraries(${target} PRIVATE HPX::hpx)
    set_target_properties(
      ${target}
      PROPERTIES CXX_STANDARD 20
                 CXX_VISIBILITY_PRESET default
                 VISIBILITY_INLINES_HIDDEN OFF
    )
  endforeach()
  # the threads of HPX count in the same counters
  target_compile_options(
    counted_loops_count PRIVATE -fprofile-instr-generate
                                -fprofile-update=atomic
  )
  target_link_options(counted_loops_count PRIVATE -fprofile-instr-generate)

  find_program(
    HPX_LLVM_PLUGINS_PROFDATA
    NAMES llvm-profdata
    HINTS ${LLVM_TOOLS_BINARY_DIR} REQUIRED
    NO_DEFAULT_PATH
  )
  set(profile ${CMAKE_CURRENT_BINARY_DIR}/counted_loops.profdata)
  add_custom_command(
    OUTPUT ${profile}
    COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${profile}.raw
            $<TARGET_FILE:counted_loops_count>
    COMMAND ${HPX_LLVM_PLUGINS_PROFDATA} merge ${profile}.raw -o ${profile}
    DEPENDS counted_loops_count
    VERBATIM
  )
  add_custom_target(counted_loops_profdata DEPENDS ${profile})
  add_dependencies(counted_loops_profile hpx_task_size counted_loops_profdata)
  target_include_directories(
    counted_loops_profile PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  target_compile_options(
    counted_loops_profile
    PRIVATE "SHELL:-include hpx/compiler/task_timing.hpp"
            -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
            -fprofile-instr-use=${profile}
  )
else()
  message(STATUS "HPX not found (set HPX_DIR): skipping the loop benchmarks")
endif()
