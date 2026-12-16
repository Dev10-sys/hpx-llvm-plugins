//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include "suspension_analysis.hpp"
#include "task_time_estimator.hpp"

#include <llvm/ADT/StringRef.h>
#include <llvm/Analysis/MemoryBuiltins.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/IR/Attributes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/Support/Casting.h>

#include <string>
#include <utility>

namespace hpx::llvm_plugins {

    namespace {

        suspension_result may_suspend(
            std::string reason, llvm::DebugLoc location)
        {
            return {std::move(reason), std::move(location)};
        }

        std::string readable_name(llvm::Function const& f)
        {
            return llvm::demangle(f.getName());
        }

        // Functions of the C and C++ runtime libraries that don't reach HPX:
        // throwing and catching exceptions, the guards of local static
        // variables, thread-local variables, and ending the program.
        bool is_runtime_function(llvm::StringRef const name)
        {
            static constexpr llvm::StringLiteral names[] = {
                "__cxa_allocate_exception",
                "__cxa_free_exception",
                "__cxa_throw",
                "__cxa_rethrow",
                "__cxa_begin_catch",
                "__cxa_end_catch",
                "__cxa_get_exception_ptr",
                "__cxa_call_unexpected",
                "__cxa_bad_cast",
                "__cxa_bad_typeid",
                "__cxa_throw_bad_array_new_length",
                "__cxa_pure_virtual",
                "__cxa_deleted_virtual",
                "_Unwind_Resume",
                "__cxa_guard_acquire",
                "__cxa_guard_release",
                "__cxa_guard_abort",
                "__cxa_atexit",
                "__cxa_thread_atexit",
                "__cxa_thread_atexit_impl",
                "__tls_get_addr",
                "_ZSt9terminatev",
                "abort",
                "__assert_fail",
                "__assert_rtn",
                "_assert",
                "_wassert",
                "__stack_chk_fail",
                "memcpy",
                "memmove",
                "memset",
                "memcmp",
                "bcmp",
            };
            for (llvm::StringLiteral const n : names)
            {
                if (n == name)
                {
                    return true;
                }
            }
            return false;
        }

        // The replaceable global operator new and delete of the standard,
        // for a size_t of any type (m, j or y in the mangled name). The
        // library info of LLVM only knows those of unsigned long.
        bool is_global_allocation_function(llvm::StringRef name)
        {
            static constexpr llvm::StringLiteral standard_suffixes[] = {
                "",
                "RKSt9nothrow_t",
                "St11align_val_t",
                "St11align_val_tRKSt9nothrow_t",
            };
            auto const is_standard_suffix = [](llvm::StringRef const rest) {
                for (llvm::StringLiteral const s : standard_suffixes)
                {
                    if (rest == s)
                    {
                        return true;
                    }
                }
                return false;
            };
            auto const consume_size = [](llvm::StringRef& rest) {
                return rest.consume_front("m") || rest.consume_front("j") ||
                    rest.consume_front("y");
            };

            if (name.consume_front("_Znw") || name.consume_front("_Zna"))
            {
                return consume_size(name) && is_standard_suffix(name);
            }
            if (name.consume_front("_ZdlPv") || name.consume_front("_ZdaPv"))
            {
                // sized or not
                consume_size(name);
                return is_standard_suffix(name);
            }
            return false;
        }

        // The standard library throws its exceptions in functions such as
        // std::__throw_length_error, which libstdc++ doesn't define inline,
        // and libc++ ends the program in __libcpp_verbose_abort. The members
        // of its exception classes (std::runtime_error, ...) don't reach HPX
        // either.
        bool is_standard_library_exception_code(llvm::Function const& f)
        {
            std::string const name = readable_name(f);
            llvm::StringRef n(name);
            if (!n.consume_front("std::"))
            {
                return false;
            }
            if (n.contains("__throw_") || n.contains("__libcpp_verbose_abort"))
            {
                return true;
            }

            // libc++'s inline namespace
            if (n.starts_with("__") && n.contains("::"))
            {
                n = n.split("::").second;
            }
            static constexpr llvm::StringLiteral exceptions[] = {
                "exception::",
                "bad_alloc::",
                "bad_array_new_length::",
                "logic_error::",
                "domain_error::",
                "invalid_argument::",
                "length_error::",
                "out_of_range::",
                "runtime_error::",
                "range_error::",
                "overflow_error::",
                "underflow_error::",
                "bad_cast::",
                "bad_typeid::",
                "bad_function_call::",
                "bad_optional_access::",
                "bad_variant_access::",
            };
            for (llvm::StringLiteral const e : exceptions)
            {
                if (n.starts_with(e))
                {
                    return true;
                }
            }
            return false;
        }

        bool is_math_function(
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
                return false;
            }
            return math_function_cycles(tli.getName(lib_func)).has_value();
        }

        // A call that allocates or frees memory (malloc, free, ...). LLVM 24
        // knows these by their allockind attribute only, which LLVM adds to
        // the library functions it knows.
        bool is_allocation_call(
            llvm::CallBase const& call, llvm::TargetLibraryInfo const& tli)
        {
#if LLVM_VERSION_MAJOR >= 24
            (void) tli;
            return llvm::isAllocationFn(&call) ||
                llvm::getFreedOperand(&call) != nullptr;
#else
            return llvm::isAllocationFn(&call, &tli) ||
                llvm::getFreedOperand(&call, &tli) != nullptr;
#endif
        }
    }    // namespace

    suspension_result suspension_analysis::check(llvm::Function& f)
    {
        if (auto const it = cache_.find(&f); it != cache_.end())
        {
            return it->second;
        }

        in_progress_.insert(&f);
        suspension_result result = compute(f);
        in_progress_.erase(&f);

        cache_.try_emplace(&f, result);
        return result;
    }

    suspension_result suspension_analysis::check_call(
        llvm::CallBase const& call, llvm::TargetLibraryInfo const& tli)
    {
        if (call.isInlineAsm())
        {
            return may_suspend("contains inline assembly", call.getDebugLoc());
        }

        llvm::Function* const callee = call.getCalledFunction();
        if (callee == nullptr)
        {
            return may_suspend(
                "calls a function through a pointer", call.getDebugLoc());
        }

        // an intrinsic that calls no code of the module (memcpy, sqrt, ...)
        if (callee->isIntrinsic())
        {
            if (callee->hasFnAttribute(llvm::Attribute::NoCallback))
            {
                return {};
            }
            return may_suspend("calls " + callee->getName().str() +
                    ", which may call other code",
                call.getDebugLoc());
        }

        // the queries are replaced by constants
        if (callee->getName() == task_time_query_name ||
            callee->getName() == never_suspends_query_name)
        {
            return {};
        }

        if (callee->isDeclaration() || callee->isInterposable())
        {
            if (is_runtime_function(callee->getName()) ||
                is_global_allocation_function(callee->getName()) ||
                is_allocation_call(call, tli) ||
                is_math_function(tli, *callee) ||
                is_standard_library_exception_code(*callee))
            {
                return {};
            }
            return may_suspend("calls " + readable_name(*callee) +
                    (callee->isDeclaration() ?
                            ", whose code is not visible here" :
                            ", whose code may be replaced when linking"),
                call.getDebugLoc());
        }

        if (in_progress_.contains(callee))
        {
            return may_suspend(
                "is recursive, through " + readable_name(*callee),
                call.getDebugLoc());
        }

        suspension_result const callee_result = check(*callee);
        if (!callee_result.never_suspends())
        {
            return may_suspend("calls " + readable_name(*callee) + ", which " +
                    callee_result.reason,
                callee_result.location ? callee_result.location :
                                         call.getDebugLoc());
        }
        return {};
    }

    suspension_result suspension_analysis::compute(llvm::Function& f)
    {
        if (f.isDeclaration())
        {
            return may_suspend("has no definition", llvm::DebugLoc());
        }

        // every block counts, the ones that throw too: a thread can suspend
        // on its way to a throw as well
        auto const& tli = fam_.getResult<llvm::TargetLibraryAnalysis>(f);
        for (llvm::BasicBlock const& block : f)
        {
            for (llvm::Instruction const& inst : block)
            {
                auto const* call = llvm::dyn_cast<llvm::CallBase>(&inst);
                if (call == nullptr)
                {
                    continue;
                }
                if (suspension_result result = check_call(*call, tli);
                    !result.never_suspends())
                {
                    return result;
                }
            }
        }
        return {};
    }
}    // namespace hpx::llvm_plugins
