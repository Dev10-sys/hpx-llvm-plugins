//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// What the estimate and the proof of no suspension know about the functions
// of the C and C++ libraries.

#pragma once

#include <llvm/ADT/StringRef.h>
#include <llvm/Analysis/TargetLibraryInfo.h>

#include <optional>
#include <string>

namespace llvm {
    class Function;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // The name of f as written in C++, for the remarks.
    [[nodiscard]] std::string readable_name(llvm::Function const& f);

    // The function of the C library that f is, if the target has it.
    [[nodiscard]] std::optional<llvm::LibFunc> library_function(
        llvm::TargetLibraryInfo const& tli, llvm::Function const& f);

    // The run time in cycles of a call of a math function of the C library
    // (sin, sinf, sinl, ...), nullopt for any other name. It is used for
    // calls of the function and as the least cost of its intrinsic
    // (llvm.sin), which targets that call the library for it cost as any
    // call. The numbers are glibc's on x86-64 (see the table), which is all a
    // task size needs: sizes are a hundred times apart.
    [[nodiscard]] std::optional<double> math_function_cycles(
        llvm::StringRef name);
}    // namespace hpx::llvm_plugins
