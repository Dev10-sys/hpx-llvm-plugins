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
  inferred_task.cpp opaque.cpp compiler_task_times.cpp
  PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
)

# The estimates without inferred_task need an HPX that asks the compiler itself
# when HPX_COMPILER_TASK_TIMES is defined.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES HPX::hpx)
set(CMAKE_REQUIRED_DEFINITIONS -DHPX_COMPILER_TASK_TIMES)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles(
  "#include <hpx/modules/thread_support.hpp>
#if !defined(HPX_HAVE_COMPILER_TASK_TIMES)
#error HPX doesn't ask the compiler for run times
#endif
int main() {}"
  HPX_LLVM_PLUGINS_HPX_ASKS_COMPILER
)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_REQUIRED_DEFINITIONS)
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)

if(HPX_LLVM_PLUGINS_HPX_ASKS_COMPILER)
  add_executable(hpx_compiler_task_times compiler_task_times.cpp opaque.cpp)
  target_link_libraries(hpx_compiler_task_times PRIVATE HPX::hpx)
  target_include_directories(
    hpx_compiler_task_times PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  target_compile_definitions(
    hpx_compiler_task_times PRIVATE HPX_COMPILER_TASK_TIMES
  )
  target_compile_options(
    hpx_compiler_task_times PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  set_target_properties(
    hpx_compiler_task_times
    PROPERTIES CXX_STANDARD 20
               CXX_VISIBILITY_PRESET default
               VISIBILITY_INLINES_HIDDEN OFF
  )
  add_dependencies(hpx_compiler_task_times hpx_task_size)
  add_test(NAME hpx.compiler_task_times COMMAND hpx_compiler_task_times
                                                --hpx:threads=2
  )
else()
  message(STATUS "HPX doesn't ask the compiler for run times: "
                 "skipping hpx.compiler_task_times"
  )
endif()
