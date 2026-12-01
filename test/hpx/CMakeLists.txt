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
    ${test} PROPERTIES CXX_STANDARD 20 CXX_VISIBILITY_PRESET default
                       VISIBILITY_INLINES_HIDDEN OFF
  )
  add_test(NAME hpx.inferred_task.${variant} COMMAND ${test}
                                                     --hpx:threads=2
  )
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
  inferred_task.cpp opaque.cpp PROPERTIES OBJECT_DEPENDS
                                          ${HPX_TASK_SIZE_PLUGIN}
)
