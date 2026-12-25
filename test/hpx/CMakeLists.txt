# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# The same test with the plugin and without it.
foreach(variant with_plugin without_plugin)
  set(test hpx_inferred_task_${variant})
  add_executable(${test} inferred_task.cpp opaque.cpp)
  target_link_libraries(${test} PRIVATE HPX::hpx)
  target_include_directories(${test} PRIVATE ${PROJECT_SOURCE_DIR}/include)
  set_target_properties(
    ${test}
    PROPERTIES CXX_STANDARD 20
               CXX_VISIBILITY_PRESET default
               VISIBILITY_INLINES_HIDDEN OFF
  )
  add_test(NAME hpx.inferred_task.${variant} COMMAND ${test} --hpx:threads=2)
endforeach()

target_compile_definitions(
  hpx_inferred_task_with_plugin PRIVATE HPX_TEST_WITH_PLUGIN
)
target_compile_options(
  hpx_inferred_task_with_plugin PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
)
add_dependencies(hpx_inferred_task_with_plugin hpx_task_size)
# compiled after the plugin is built, and again when it changes
set_source_files_properties(
  inferred_task.cpp opaque.cpp task_timing.cpp
  PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
)

# The estimates without inferred_task need an HPX that asks a function for its
# timing with the types of the arguments.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES HPX::hpx)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles(
  "#include <hpx/modules/thread_support.hpp>
template struct hpx::traits::get_task_timing_for<int, int>;
int main() {}" HPX_LLVM_PLUGINS_HPX_ASKS_WITH_ARGUMENTS
)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)

if(HPX_LLVM_PLUGINS_HPX_ASKS_WITH_ARGUMENTS)
  add_executable(hpx_task_timing task_timing.cpp opaque.cpp)
  target_link_libraries(hpx_task_timing PRIVATE HPX::hpx)
  target_include_directories(
    hpx_task_timing PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  target_compile_options(
    hpx_task_timing PRIVATE "SHELL:-include hpx/compiler/task_timing.hpp"
                            -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  set_target_properties(
    hpx_task_timing
    PROPERTIES CXX_STANDARD 20
               CXX_VISIBILITY_PRESET default
               VISIBILITY_INLINES_HIDDEN OFF
  )
  add_dependencies(hpx_task_timing hpx_task_size)
  add_test(NAME hpx.task_timing COMMAND hpx_task_timing --hpx:threads=2)
else()
  message(STATUS "HPX doesn't ask with the types of the arguments: "
                 "skipping hpx.task_timing"
  )
endif()
