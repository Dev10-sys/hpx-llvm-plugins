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
  inferred_task.cpp opaque.cpp compiler_annotations.cpp
  PROPERTIES OBJECT_DEPENDS ${HPX_TASK_SIZE_PLUGIN}
)

# The estimates without inferred_task need an HPX that asks the compiler itself
# when HPX_COMPILER_ANNOTATIONS is defined.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES HPX::hpx)
set(CMAKE_REQUIRED_DEFINITIONS -DHPX_COMPILER_ANNOTATIONS)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles(
  "#include <hpx/modules/thread_support.hpp>
#if !defined(HPX_HAVE_COMPILER_ANNOTATIONS)
#error HPX doesn't ask the compiler for run times
#endif
int main() {}"
  HPX_LLVM_PLUGINS_HPX_ASKS_COMPILER
)
# and, from a later change of HPX, for the stack sizes of functions
check_cxx_source_compiles(
  "#include <hpx/modules/threading_base.hpp>
static_assert(noexcept(hpx::traits::detail::compiler_never_suspends<int>()));
int main() {
  return static_cast<int>(hpx::threads::detail::set_stack_size<int>(
      hpx::threads::thread_stacksize::default_, [](int) {}));
}"
  HPX_LLVM_PLUGINS_HPX_ASKS_FOR_STACK_SIZES
)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_REQUIRED_DEFINITIONS)
unset(CMAKE_TRY_COMPILE_TARGET_TYPE)

if(HPX_LLVM_PLUGINS_HPX_ASKS_COMPILER)
  add_executable(hpx_compiler_annotations compiler_annotations.cpp opaque.cpp)
  target_link_libraries(hpx_compiler_annotations PRIVATE HPX::hpx)
  target_include_directories(
    hpx_compiler_annotations PRIVATE ${PROJECT_SOURCE_DIR}/include
  )
  target_compile_definitions(
    hpx_compiler_annotations PRIVATE HPX_COMPILER_ANNOTATIONS
  )
  if(HPX_LLVM_PLUGINS_HPX_ASKS_FOR_STACK_SIZES)
    target_compile_definitions(
      hpx_compiler_annotations PRIVATE HPX_TEST_STACK_SIZES
    )
  endif()
  target_compile_options(
    hpx_compiler_annotations PRIVATE -fpass-plugin=${HPX_TASK_SIZE_PLUGIN}
  )
  set_target_properties(
    hpx_compiler_annotations
    PROPERTIES CXX_STANDARD 20
               CXX_VISIBILITY_PRESET default
               VISIBILITY_INLINES_HIDDEN OFF
  )
  add_dependencies(hpx_compiler_annotations hpx_task_size)
  add_test(NAME hpx.compiler_annotations COMMAND hpx_compiler_annotations
                                                 --hpx:threads=2
  )
else()
  message(STATUS "HPX doesn't ask the compiler for run times: "
                 "skipping hpx.compiler_annotations"
  )
endif()
