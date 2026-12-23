# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

cmake_minimum_required(VERSION 3.20)

# C as well: the CMake package of some builds of LLVM (Homebrew's) checks for C
# headers
project(
  hpx_llvm_plugins
  VERSION 0.1.0
  LANGUAGES C CXX
)

option(HPX_LLVM_PLUGINS_WITH_TESTS "Build the tests" ON)
option(HPX_LLVM_PLUGINS_WITH_BENCHMARKS
       "Build the benchmark of the estimates (needs the clang of LLVM)" OFF
)
option(HPX_LLVM_PLUGINS_WITH_WARNINGS_AS_ERRORS
       "Turn the compiler's warnings for the plugins into errors" OFF
)

find_package(LLVM REQUIRED CONFIG)
if(LLVM_VERSION_MAJOR VERSION_LESS 23)
  message(
    FATAL_ERROR
      "The plugins need LLVM 23 or newer, found ${LLVM_PACKAGE_VERSION} "
      "(${LLVM_DIR})"
  )
endif()
message(STATUS "LLVM ${LLVM_PACKAGE_VERSION} from ${LLVM_DIR}")

include(GNUInstallDirs)

# The plugins are loaded into clang and opt, so they are built the way LLVM was:
# with its standard and its RTTI setting, and with their symbols hidden but for
# the entry point, so that they don't clash with the host's.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

add_subdirectory(plugins/task_size)

if(HPX_LLVM_PLUGINS_WITH_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

if(HPX_LLVM_PLUGINS_WITH_BENCHMARKS)
  add_subdirectory(bench)
endif()

install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# find_package(HPXLLVMPlugins) provides the target HPXLLVMPlugins::task_size
include(CMakePackageConfigHelpers)
set(HPX_LLVM_PLUGINS_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/HPXLLVMPlugins)
set(HPX_TASK_SIZE_PLUGIN_INSTALL_PATH
    ${CMAKE_INSTALL_LIBDIR}/hpx_task_size${CMAKE_SHARED_MODULE_SUFFIX}
)
configure_package_config_file(
  cmake/HPXLLVMPluginsConfig.cmake.in
  ${PROJECT_BINARY_DIR}/HPXLLVMPluginsConfig.cmake
  INSTALL_DESTINATION ${HPX_LLVM_PLUGINS_CMAKE_DIR}
  PATH_VARS HPX_TASK_SIZE_PLUGIN_INSTALL_PATH CMAKE_INSTALL_INCLUDEDIR
)
write_basic_package_version_file(
  ${PROJECT_BINARY_DIR}/HPXLLVMPluginsConfigVersion.cmake
  COMPATIBILITY SameMinorVersion
)
install(FILES ${PROJECT_BINARY_DIR}/HPXLLVMPluginsConfig.cmake
              ${PROJECT_BINARY_DIR}/HPXLLVMPluginsConfigVersion.cmake
        DESTINATION ${HPX_LLVM_PLUGINS_CMAKE_DIR}
)
