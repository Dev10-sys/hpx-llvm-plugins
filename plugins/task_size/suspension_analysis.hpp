//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/DebugLoc.h>
#include <llvm/IR/PassManager.h>

#include <cstddef>
#include <string>

namespace llvm {
    class CallBase;
    class Function;
    class TargetLibraryInfo;
}    // namespace llvm

namespace hpx::llvm_plugins {

    // Whether a call of a function never suspends the HPX thread that runs
    // it, or why that isn't proven.
    struct suspension_result
    {
        // why the function may suspend, a phrase that completes "the
        // function ...", empty if it never suspends
        std::string reason;

        // where in the code the reason is, if that is known
        llvm::DebugLoc location;

        // whether it isn't proven only because the calls were nested too
        // deep (see max_call_depth), which depends on where the function
        // was reached from
        bool too_deep = false;

        [[nodiscard]] bool never_suspends() const noexcept
        {
            return reason.empty();
        }
    };

    // Proves that a function never suspends the HPX thread that runs it, so
    // that the thread needs no stack of its own (thread_stacksize::nostack).
    // An HPX thread suspends only in HPX's code that switches threads, which
    // is in the HPX library and is reached through calls whose code the
    // module doesn't have. A function never suspends if, on every path, the
    // ones that throw included, it calls only functions of the module that
    // never suspend, intrinsics, and the functions of the C and C++ libraries
    // that can't reach HPX: the math functions, memory allocation, and
    // throwing and catching exceptions.
    //
    // Any other call, a call through a pointer, inline assembly or recursion
    // may suspend. A thread without a stack that suspends ends the program,
    // so unlike the run time estimate this is a guarantee: what isn't proven
    // may suspend.
    class suspension_analysis
    {
    public:
        explicit suspension_analysis(llvm::FunctionAnalysisManager& fam)
          : fam_(fam)
        {
        }

        [[nodiscard]] suspension_result check(llvm::Function& f);

    private:
        [[nodiscard]] suspension_result compute(llvm::Function& f);
        [[nodiscard]] suspension_result check_call(
            llvm::CallBase const& call, llvm::TargetLibraryInfo const& tli);

        // A result cut short by the depth of the calls holds for the depth
        // it was computed with, and for any smaller one.
        struct cached_result
        {
            suspension_result result;
            std::size_t depth_left;
        };

        llvm::FunctionAnalysisManager& fam_;
        llvm::DenseMap<llvm::Function const*, cached_result> cache_;
        llvm::SmallPtrSet<llvm::Function const*, 8> in_progress_;
    };

    // The name of the query that HPX emits for the stack size of a function
    // and the plugin replaces: 1 if the function never suspends, else 0.
    inline constexpr char const never_suspends_query_name[] =
        "hpx_task_never_suspends_v1";
}    // namespace hpx::llvm_plugins
