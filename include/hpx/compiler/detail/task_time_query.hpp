//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The query of the hpx_task_size pass plugin and the timing of a call that
// follows from its answer, for inferred_task.hpp and task_timing.hpp.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/timing.hpp>

#include <cstdint>
#include <type_traits>

#if defined(__clang__) && !defined(_MSC_VER) &&                                \
    !defined(HPX_COMPILER_NO_TASK_TIME_QUERIES)
#define HPX_COMPILER_HAVE_TASK_TIME_QUERIES

// The query the plugin replaces: the run time of one call of the given probe
// in picoseconds, 0 if there is no estimate. This definition is what runs if
// the plugin is not loaded. It is weak so that the optimizer can't look into
// it and fold the calls to 0 before the plugin gets to see them.
extern "C" __attribute__((weak)) std::int64_t hpx_task_time_ps_v1(
    void (*)()) noexcept
{
    return 0;
}
#endif

// HPX asks a function for its run time with the types of its arguments through
// this trait. An HPX that doesn't have it yet doesn't use its specializations.
namespace hpx::traits {

    template <typename F, typename... Args>
    struct get_task_timing_for;
}    // namespace hpx::traits

namespace hpx::compiler::detail {

    // The function the plugin estimates: one call of f with arguments of the
    // types Args. It returns the result, so that the optimizer keeps the work
    // that produces it. It is never called.
    template <typename F, typename... Args>
    decltype(auto) task_time_probe(F f, Args... args)
    {
        return HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Args, args)...);
    }

    // The estimated run time in picoseconds of a call of an F with arguments
    // of the types Args, 0 if there is none.
    template <typename F, typename... Args>
    [[nodiscard]] std::int64_t estimated_time_for() noexcept
    {
#if defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES)
        if constexpr (std::is_invocable_v<F&, Args...>)
        {
            return hpx_task_time_ps_v1(
                reinterpret_cast<void (*)()>(&task_time_probe<F&, Args...>));
        }
        else if constexpr (std::is_invocable_v<F const&, Args...>)
        {
            return hpx_task_time_ps_v1(reinterpret_cast<void (*)()>(
                &task_time_probe<F const&, Args...>));
        }
        else
#endif
        {
            return 0;
        }
    }

    // The function objects of the library's builtin operations keep the
    // run time HPX derives from the bytes they read and write.
    template <typename F>
    inline constexpr bool is_library_operation_v =
        hpx::traits::is_transparent_builtin_operation<F>::value ||
        hpx::traits::is_typed_builtin_operation<F>::value ||
        hpx::traits::is_memory_bound_builtin_operation<F>::value;

    [[nodiscard]] inline hpx::threads::task_size size_of_time(
        std::int64_t const ps) noexcept
    {
        if (ps <= 0)
        {
            return hpx::threads::task_size::unknown;
        }
        return hpx::threads::task_size_of_duration(
            hpx::chrono::picoseconds(ps));
    }

    // The timing of a call of f with arguments of the types Args: what f was
    // given or, if that is neither a size nor a time nor bytes, the estimate.
    template <typename F, typename... Args>
    [[nodiscard]] hpx::threads::task_size_and_time timing_for(
        F const& f) noexcept
    {
        hpx::threads::task_size_and_time timing{
            hpx::traits::get_task_size_for<F, Args...>::call(f),
            hpx::traits::get_task_time<F>::call(f),
            hpx::traits::get_task_bytes<F>::call(f),
            hpx::traits::get_task_bytes_factor<F>::call(f),
            hpx::traits::get_task_footprint<F>::call(f),
            hpx::traits::get_task_operations_time<F>::call(f),
            hpx::traits::get_task_core_cost<F>::call(f)};

        if constexpr (!is_library_operation_v<F>)
        {
            if (timing.size == hpx::threads::task_size::unknown &&
                timing.time.count() == 0 && timing.bytes == 0)
            {
                std::int64_t const ps = estimated_time_for<F, Args...>();
                timing.size = size_of_time(ps);
                timing.time = hpx::chrono::picoseconds(ps);
            }
        }
        return timing;
    }
}    // namespace hpx::compiler::detail
