//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/compiler/task_timing.hpp
///
/// Gives HPX's parallel algorithms the run times that the hpx_task_size pass
/// plugin estimates for the functions they call, without a change to the code
/// that calls the algorithms: include this header before the functions are
/// given to them, or let the compiler include it (-include
/// hpx/compiler/task_timing.hpp), as the CMake target
/// HPXLLVMPlugins::task_size does, and load the plugin
/// (-fpass-plugin=hpx_task_size.so). Every source file of a program should
/// include it, or none.
///
/// The algorithms ask a function for its timing with the types of the
/// arguments they call it with (hpx::traits::get_task_timing_for), so that
/// generic functions are estimated as well. A size, a run time or a number of
/// bytes the function was given wins over the estimate. A function without an
/// estimate keeps an unknown size.

#pragma once

#include <hpx/compiler/detail/task_time_query.hpp>

#include <hpx/modules/thread_support.hpp>

#include <type_traits>

#if defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES)
// HPX looks into qualified functions and wrappers itself, and asks for the
// function inside.
template <typename F, typename... Args>
    requires(std::is_same_v<F, std::remove_cvref_t<F>> &&
        !hpx::traits::wrapping_function<F>)
struct hpx::traits::get_task_timing_for<F, Args...>
{
    [[nodiscard]] static threads::task_size_and_time call(F const& f) noexcept
    {
        return hpx::compiler::detail::timing_for<F, Args...>(f);
    }
};
#endif
