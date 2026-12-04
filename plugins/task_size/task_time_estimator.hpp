//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/IR/DebugLoc.h>
#include <llvm/IR/PassManager.h>

#include <optional>
#include <string>

namespace llvm {
    class CallBase;
    class Function;
    class TargetLibraryInfo;
    class TargetTransformInfo;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // The estimated run time of one call of a function in cycles, or why
    // there is none.
    struct task_time_estimate
    {
        double cycles = 0.0;

        // why there is no estimate, a phrase that completes "the function
        // ...", empty if the estimate is known
        std::string unknown_reason;

        // where in the code the reason is, if that is known
        llvm::DebugLoc location;

        [[nodiscard]] bool known() const noexcept
        {
            return unknown_reason.empty();
        }
    };

    // Estimates the run time of a call of a function from its code: the cost
    // the target gives each instruction (TargetTransformInfo, reciprocal
    // throughput), weighted by how often the instruction runs. Branches are
    // weighted by their probabilities (BlockFrequencyInfo), loops by their
    // trip counts or, failing that, the bounds of their trip counts
    // (ScalarEvolution), and calls by the estimate of the callee. The code
    // that can't return (a throw, a failed bounds check) doesn't count.
    //
    // There is no estimate for a function that loops without a trip count
    // or a bound for it, has a loop with more than one entry, calls a
    // function whose code isn't in the module (other than the math functions
    // of the C library), calls through a pointer, recurses, contains inline
    // assembly, never returns, copies a number of bytes known only at run
    // time, or accesses memory at addresses computed from data it loads
    // (v[index[i]]): a guess would be worse than nothing, as HPX treats an
    // unknown size as no hint at all.
    class task_time_estimator
    {
    public:
        explicit task_time_estimator(llvm::FunctionAnalysisManager& fam)
          : fam_(fam)
        {
        }

        [[nodiscard]] task_time_estimate estimate(llvm::Function& f);

    private:
        [[nodiscard]] task_time_estimate compute(llvm::Function& f);
        [[nodiscard]] task_time_estimate call_cycles(llvm::CallBase const& call,
            llvm::TargetTransformInfo const& tti,
            llvm::TargetLibraryInfo const& tli);

        llvm::FunctionAnalysisManager& fam_;
        llvm::DenseMap<llvm::Function const*, task_time_estimate> cache_;
        llvm::SmallPtrSet<llvm::Function const*, 8> in_progress_;
    };

    // The run time in cycles of a call of a math function of the C library
    // (sin, sinf, sinl, ...), nullopt for any other name. It is used for
    // calls of the function and as the least cost of its intrinsic
    // (llvm.sin), which targets that call the library for it cost as any
    // call. The numbers are glibc's on x86-64 (see the table), which is all a
    // task size needs: sizes are a hundred times apart.
    [[nodiscard]] std::optional<double> math_function_cycles(
        llvm::StringRef name);

    // The name of the query that hpx/compiler/inferred_task.hpp emits and the
    // plugin replaces.
    inline constexpr char const task_time_query_name[] = "hpx_task_time_ps_v1";
}    // namespace hpx::llvm_plugins
