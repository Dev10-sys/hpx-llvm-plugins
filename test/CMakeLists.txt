# Copyright (c) 2026 Dev10-sys
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

find_program(
  HPX_LLVM_PLUGINS_LIT
  NAMES lit-${LLVM_VERSION_MAJOR} llvm-lit lit
  HINTS ${LLVM_TOOLS_BINARY_DIR} REQUIRED
)
find_program(
  HPX_LLVM_PLUGINS_CLANGXX
  NAMES clang++
  HINTS ${LLVM_TOOLS_BINARY_DIR} REQUIRED
  NO_DEFAULT_PATH
)

# the plugin's path is a generator expression, resolved by file(GENERATE)
configure_file(lit.site.cfg.py.in lit.site.cfg.py.configured @ONLY)
file(
  GENERATE
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  INPUT ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py.configured
)

add_test(NAME lit COMMAND ${HPX_LLVM_PLUGINS_LIT} -v
                          ${CMAKE_CURRENT_BINARY_DIR}
)
set_tests_properties(lit PROPERTIES DEPENDS hpx_task_size)

find_package(HPX CONFIG QUIET)
if(HPX_FOUND)
  message(STATUS "HPX ${HPX_VERSION} from ${HPX_DIR}: building the HPX tests")
  add_subdirectory(hpx)
else()
  message(STATUS "HPX not found (set HPX_DIR): skipping the HPX tests")
endif()
