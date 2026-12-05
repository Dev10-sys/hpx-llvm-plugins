//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The queries of HPX without HPX, for the tests of the plugin alone: the same
// weak queries, the same probe.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <utility>

extern "C" __attribute__((weak)) std::int64_t hpx_task_time_ps_v1(
    void (*)()) noexcept
{
    return 0;
}

extern "C" __attribute__((weak)) int hpx_task_never_suspends_v1(
    void (*)()) noexcept
{
    return 0;
}

// In a namespace of HPX, as the queries of HPX are: the remarks look past
// them for the user's code.
namespace hpx::compiler::detail {

    template <typename F, typename... Args>
    decltype(auto) task_time_probe(F f, Args... args)
    {
        return std::invoke(std::forward<F>(f), std::forward<Args>(args)...);
    }

    // The estimated run time in picoseconds of a call of f with arguments of
    // the types Args.
    template <typename... Args, typename F>
    std::int64_t task_time_of(F& f)
    {
        return hpx_task_time_ps_v1(
            reinterpret_cast<void (*)()>(&task_time_probe<F&, Args...>));
    }

    // Whether a call of f with arguments of the types Args never suspends.
    template <typename... Args, typename F>
    bool never_suspends(F& f)
    {
        return hpx_task_never_suspends_v1(reinterpret_cast<void (*)()>(
                   &task_time_probe<F&, Args...>)) != 0;
    }
}    // namespace hpx::compiler::detail

using hpx::compiler::detail::never_suspends;
using hpx::compiler::detail::task_time_of;

inline int failures = 0;

#define CHECK(expr)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(expr))                                                           \
        {                                                                      \
            std::printf(                                                       \
                "%s:%d: check failed: %s\n", __FILE__, __LINE__, #expr);       \
            ++failures;                                                        \
        }                                                                      \
    } while (false)

#define CHECK_BETWEEN(low, value, high)                                        \
    do                                                                         \
    {                                                                          \
        double const v_ = static_cast<double>(value);                          \
        if (!(v_ >= (low) && v_ <= (high)))                                    \
        {                                                                      \
            std::printf("%s:%d: %s = %g, not in [%g, %g]\n", __FILE__,         \
                __LINE__, #value, v_, static_cast<double>(low),                \
                static_cast<double>(high));                                    \
            ++failures;                                                        \
        }                                                                      \
    } while (false)

// the task sizes of HPX, in picoseconds
inline constexpr std::int64_t small_ps = 100'000;
inline constexpr std::int64_t medium_ps = 10'000'000;
inline constexpr std::int64_t large_ps = 1'000'000'000;
