//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include "captured_values.hpp"

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/DebugLoc.h>
#include <llvm/IR/PassManager.h>

#include <cstddef>
#include <string>
#include <utility>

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

        // whether there is no estimate only because the calls were nested
        // too deep (see max_call_depth), which depends on where the
        // function was reached from
        bool too_deep = false;

        [[nodiscard]] bool known() const noexcept
        {
            return unknown_reason.empty();
        }
    };

    // Estimates the run time of a call of a function from its code: the cost
    // the target gives each instruction (TargetTransformInfo, reciprocal
    // throughput), weighted by how often the instruction runs. Branches are
    // weighted by their probabilities (BlockFrequencyInfo), loops by their
    // trip counts or, failing that, the average of the iterations that a
    // profile counted, or the bounds of their trip counts (ScalarEvolution),
    // and calls by the estimate of the callee. The code that can't return (a
    // throw, a failed bounds check) doesn't count.
    //
    // There is no estimate for a function that loops without a trip count,
    // counts or a bound, has a loop with more than one entry, calls a
    // function whose code isn't in the module (other than the math functions
    // of the C library), calls through a pointer, recurses, contains inline
    // assembly, never returns, copies a number of bytes known only at run
    // time, or accesses memory at addresses computed from data it loads
    // (v[index[i]]), other than along a row of a matrix whose length is
    // captured: a guess would be worse than nothing, as HPX treats an unknown
    // size as no hint at all.
    class task_time_estimator
    {
    public:
        // has_profile: whether the module was compiled with the counts of a
        // run of the program (-fprofile-instr-use, -fprofile-use)
        task_time_estimator(
            llvm::FunctionAnalysisManager& fam, bool has_profile)
          : fam_(fam)
          , has_profile_(has_profile)
        {
        }

        [[nodiscard]] task_time_estimate estimate(llvm::Function& probe);

    private:
        // objects: the arguments of f that point to the function object
        [[nodiscard]] task_time_estimate estimate(
            llvm::Function& f, captured_values::argument_set objects);
        [[nodiscard]] task_time_estimate compute(
            llvm::Function& f, captured_values::argument_set objects);
        [[nodiscard]] task_time_estimate call_cycles(llvm::CallBase const& call,
            llvm::TargetTransformInfo const& tti,
            llvm::TargetLibraryInfo const& tli, captured_values& captures);

        // An estimate cut short by the depth of the calls holds for the
        // depth it was computed with, and for any smaller one.
        struct cached_estimate
        {
            task_time_estimate time;
            std::size_t depth_left;
        };

        llvm::FunctionAnalysisManager& fam_;
        bool has_profile_;
        llvm::DenseMap<
            std::pair<llvm::Function const*, captured_values::argument_set>,
            cached_estimate>
            cache_;
        llvm::SmallPtrSet<llvm::Function const*, 8> in_progress_;
    };

    // The name of the query that hpx/compiler/inferred_task.hpp emits and the
    // plugin replaces.
    inline constexpr char const task_time_query_name[] = "hpx_task_time_ps_v1";

    // The deepest nesting of calls the analyses follow. They recurse into
    // each callee, and a chain of thousands of calls that aren't inlined
    // would exhaust the stack of the compiler. A function that calls deeper
    // gets no estimate and may suspend.
    inline constexpr std::size_t max_call_depth = 64;
}    // namespace hpx::llvm_plugins
