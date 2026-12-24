# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# A module, not linked against LLVM: its LLVM symbols are those of the clang or
# opt that loads it.
add_library(
  hpx_task_size MODULE
  captured_values.cpp
  fold_task_time_queries.cpp
  library_functions.cpp
  mark_expected_loops.cpp
  plugin.cpp
  suspension_analysis.cpp
  task_time_estimator.cpp
)
set_target_properties(
  hpx_task_size PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY
                                     ${PROJECT_BINARY_DIR}/lib
)
set(HPX_TASK_SIZE_PLUGIN
    ${PROJECT_BINARY_DIR}/lib/hpx_task_size${CMAKE_SHARED_MODULE_SUFFIX}
    CACHE INTERNAL "The path of the task size plugin"
)

target_include_directories(hpx_task_size SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
separate_arguments(hpx_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(hpx_task_size PRIVATE ${hpx_llvm_definitions})

if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(hpx_task_size PRIVATE -fno-rtti)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(hpx_task_size PRIVATE -Wall -Wextra)
  if(HPX_LLVM_PLUGINS_WITH_WARNINGS_AS_ERRORS)
    target_compile_options(hpx_task_size PRIVATE -Werror)
  endif()
endif()
if(APPLE)
  target_link_options(hpx_task_size PRIVATE -undefined dynamic_lookup)
elseif(WIN32)
  # A DLL can't leave symbols undefined: it links against the LLVM DLL that
  # clang and opt use, which only an LLVM built with LLVM_LINK_LLVM_DYLIB has
  # (MSYS2's does, the official Windows releases don't).
  if(NOT LLVM_LINK_LLVM_DYLIB)
    message(
      FATAL_ERROR
        "On Windows, the plugin needs an LLVM built with LLVM_LINK_LLVM_DYLIB"
    )
  endif()
  target_link_libraries(hpx_task_size PRIVATE LLVM)
endif()

install(TARGETS hpx_task_size LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
