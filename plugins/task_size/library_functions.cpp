//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "library_functions.hpp"

#include <llvm/ADT/STLExtras.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/IR/Function.h>

#include <array>
#include <optional>
#include <string>

namespace hpx::llvm_plugins {

    std::string readable_name(llvm::Function const& f)
    {
        return llvm::demangle(f.getName());
    }

    std::optional<llvm::LibFunc> library_function(
        llvm::TargetLibraryInfo const& tli, llvm::Function const& f)
    {
#if LLVM_VERSION_MAJOR >= 24
        llvm::LibFunc const lib_func = tli.getLibFunc(f);
        if (lib_func == llvm::NotLibFunc || !tli.has(lib_func))
#else
        llvm::LibFunc lib_func;
        if (!tli.getLibFunc(f, lib_func) || !tli.has(lib_func))
#endif
        {
            return std::nullopt;
        }
        return lib_func;
    }

    std::optional<double> math_function_cycles(llvm::StringRef const name)
    {
        struct entry
        {
            llvm::StringLiteral name;
            double cycles;
        };

        // In cycles (-hpx-task-size-cycle-ps). sqrt, exp, log, sin and pow are
        // measured (bench/estimate_accuracy.cpp, glibc 2.43, Ryzen 5 7235HS);
        // the others are scaled from the measured function closest to them.
        // clang-format off
        static constexpr std::array<entry, 51> table = {{
            {"fabs", 2}, {"copysign", 2}, {"fmin", 2}, {"fmax", 2},
            {"fdim", 2}, {"floor", 2}, {"ceil", 2}, {"trunc", 2},
            {"round", 2}, {"rint", 2}, {"nearbyint", 2}, {"lround", 2},
            {"llround", 2}, {"lrint", 2}, {"llrint", 2}, {"ldexp", 5},
            {"frexp", 5}, {"fma", 2},
            {"sqrt", 12},
            {"exp", 30}, {"exp2", 30}, {"exp10", 30}, {"log", 30},
            {"log2", 30}, {"log10", 30}, {"logb", 30},
            {"expm1", 40}, {"log1p", 40}, {"cbrt", 40}, {"hypot", 40},
            {"fmod", 40}, {"remainder", 40}, {"remquo", 40},
            {"sin", 50}, {"cos", 50}, {"tan", 60}, {"asin", 50},
            {"acos", 50}, {"atan", 50}, {"erf", 50}, {"erfc", 50},
            {"atan2", 70}, {"sinh", 70}, {"cosh", 70}, {"tanh", 70},
            {"asinh", 70}, {"acosh", 70}, {"atanh", 70}, {"pow", 70},
            {"tgamma", 120}, {"lgamma", 120},
        }};
        // clang-format on

        auto const find = [](llvm::StringRef const n) -> std::optional<double> {
            auto const it = llvm::find_if(
                table, [n](entry const& e) { return e.name == n; });
            if (it == table.end())
            {
                return std::nullopt;
            }
            return it->cycles;
        };

        if (auto const cycles = find(name))
        {
            return cycles;
        }

        // the float and long double variants: sinf, sinl
        if (name.ends_with("f") || name.ends_with("l"))
        {
            return find(name.drop_back());
        }
        return std::nullopt;
    }
}    // namespace hpx::llvm_plugins
