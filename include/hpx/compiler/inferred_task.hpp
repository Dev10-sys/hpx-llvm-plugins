//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/compiler/inferred_task.hpp
///
/// Lets the compiler estimate the run time of a function given to HPX. The
/// estimate comes from the hpx_task_size pass plugin: built with it
/// (-fpass-plugin=hpx_task_size.so), each query below is replaced at compile
/// time by the run time the plugin derives from the optimized code of the
/// function. Built without it, or with another compiler, the queries return
/// nothing and the function behaves as if it wasn't wrapped.
///
/// A size or a run time the user gives always wins over the estimate:
/// inferred_task(nano_task(f)) is a nano task whatever the compiler estimates.
///
/// The functions given to HPX's parallel algorithms are estimated without the
/// wrapper if hpx/compiler/task_timing.hpp is included. The wrapper is for an
/// HPX that doesn't ask with the types of the arguments yet, for single
/// functions, and for hpx::post and hpx::async.

#pragma once

#include <hpx/compiler/detail/task_time_query.hpp>

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace hpx::compiler {

    ///////////////////////////////////////////////////////////////////////////
    /// A function whose run time the compiler estimates, see inferred_task.
    template <typename F>
    struct inferred_function
    {
        F f;

        // constrained, so that the wrapper is invocable exactly as f is
        // (callers detect which arguments f takes)
        template <typename... Ts>
            requires(hpx::is_invocable_v<F&, Ts...>)
        decltype(auto) operator()(Ts&&... ts)
        {
            return HPX_INVOKE(f, HPX_FORWARD(Ts, ts)...);
        }

        template <typename... Ts>
            requires(hpx::is_invocable_v<F const&, Ts...>)
        decltype(auto) operator()(Ts&&... ts) const
        {
            return HPX_INVOKE(f, HPX_FORWARD(Ts, ts)...);
        }
    };

    /// \brief Returns a function whose run time the compiler estimates from
    ///        its code.
    ///
    /// The estimate reaches HPX through the same traits as a size given
    /// with hpx::with_task_size or a time given with hpx::timed_task. A size
    /// or a time that \a f already has wins over the estimate. A function
    /// the compiler can't estimate (a call into code it doesn't see, a loop
    /// without a known trip count, recursion) keeps an unknown size.
    ///
    /// \param f Function to wrap
    template <typename F>
    constexpr inferred_function<std::decay_t<F>> inferred_task(F&& f)
    {
        return {HPX_FORWARD(F, f)};
    }
}    // namespace hpx::compiler

namespace hpx::compiler::detail {

    template <typename T>
    inline constexpr bool is_unknown_argument_v =
        std::is_same_v<std::remove_cvref_t<T>,
            hpx::parallel::detail::unknown_task_size_argument>;

    // The parameters of the only call operator of F, for a run time that is
    // read without the types of the arguments (see estimated_time_of).
    // Overloaded and generic call operators have none.
    template <typename... Params>
    struct parameter_list
    {
    };

    template <typename F, typename Enable = void>
    struct call_parameters
    {
    };

    template <typename R, typename... Ps>
    struct call_parameters<R (*)(Ps...)>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename R, typename... Ps>
    struct call_parameters<R (*)(Ps...) noexcept>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename R, typename C, typename... Ps>
    struct call_parameters<R (C::*)(Ps...)>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename R, typename C, typename... Ps>
    struct call_parameters<R (C::*)(Ps...) noexcept>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename R, typename C, typename... Ps>
    struct call_parameters<R (C::*)(Ps...) const>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename R, typename C, typename... Ps>
    struct call_parameters<R (C::*)(Ps...) const noexcept>
    {
        using type = parameter_list<Ps...>;
    };

    template <typename F>
    struct call_parameters<F,
        std::enable_if_t<std::is_class_v<F> &&
            std::is_member_function_pointer_v<decltype(&F::operator())>>>
      : call_parameters<decltype(&F::operator())>
    {
    };

    template <typename F, typename List>
    struct estimated_time_with;

    template <typename F, typename... Ps>
    struct estimated_time_with<F, parameter_list<Ps...>>
    {
        [[nodiscard]] static std::int64_t call() noexcept
        {
            return estimated_time_for<F, Ps...>();
        }
    };

    // The estimated run time of a call of f where the types of the
    // arguments are not known (hpx::traits::get_task_time, and the size of a
    // task given to hpx::post): with the parameters of its only call
    // operator, or without arguments.
    template <typename F>
    [[nodiscard]] std::int64_t estimated_time_of() noexcept
    {
        if constexpr (requires { typename call_parameters<F>::type; })
        {
            return estimated_time_with<F,
                typename call_parameters<F>::type>::call();
        }
        else if constexpr (std::is_invocable_v<F&>)
        {
            return estimated_time_for<F>();
        }
        else
        {
            return 0;
        }
    }
}    // namespace hpx::compiler::detail

///////////////////////////////////////////////////////////////////////////////
// A size given to the wrapped function wins over the estimate, and the
// default wins over a missing estimate.
template <typename F, hpx::threads::task_size Default>
struct hpx::traits::get_task_size<hpx::compiler::inferred_function<F>, Default>
{
    static constexpr threads::task_size value =
        get_task_size<F, Default>::value;

    [[nodiscard]] static threads::task_size call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        if (threads::task_size const size = get_task_size<F>::call(f.f);
            size != threads::task_size::unknown)
        {
            return size;
        }
        if constexpr (!hpx::compiler::detail::is_library_operation_v<F>)
        {
            if (threads::task_size const size =
                    hpx::compiler::detail::size_of_time(
                        hpx::compiler::detail::estimated_time_of<F>());
                size != threads::task_size::unknown)
            {
                return size;
            }
        }
        return Default;
    }
};

template <typename F, typename... Args>
struct hpx::traits::get_task_size_for<hpx::compiler::inferred_function<F>,
    Args...>
{
    static constexpr threads::task_size value =
        get_task_size_for<F, Args...>::value;

    [[nodiscard]] static threads::task_size call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        if (threads::task_size const size =
                get_task_size_for<F, Args...>::call(f.f);
            size != threads::task_size::unknown)
        {
            return size;
        }
        if constexpr (hpx::compiler::detail::is_library_operation_v<F> ||
            (hpx::compiler::detail::is_unknown_argument_v<Args> || ...))
        {
            // an argument passed through a projection has no known type and
            // is not used to instantiate f
            return threads::task_size::unknown;
        }
        else
        {
            return hpx::compiler::detail::size_of_time(
                hpx::compiler::detail::estimated_time_for<F, Args...>());
        }
    }
};

// Where HPX asks with the types of the arguments, the estimate is a time for
// a generic function as well.
template <typename F, typename... Args>
struct hpx::traits::get_task_timing_for<hpx::compiler::inferred_function<F>,
    Args...>
{
    [[nodiscard]] static threads::task_size_and_time call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return hpx::compiler::detail::timing_for<F, Args...>(f.f);
    }
};

// The estimate is a time only for a function that gives neither a time nor a
// size: task_size_chunk_size reads the time before the size, so a time from
// the compiler would hide a size from the user.
template <typename F>
struct hpx::traits::get_task_time<hpx::compiler::inferred_function<F>>
{
    [[nodiscard]] static hpx::chrono::picoseconds call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        if (hpx::chrono::picoseconds const time = get_task_time<F>::call(f.f);
            time.count() > 0)
        {
            return time;
        }
        if constexpr (hpx::compiler::detail::is_library_operation_v<F>)
        {
            return hpx::chrono::picoseconds(0);
        }
        else
        {
            if (get_task_size<F>::call(f.f) != threads::task_size::unknown)
            {
                return hpx::chrono::picoseconds(0);
            }
            return hpx::chrono::picoseconds(
                hpx::compiler::detail::estimated_time_of<F>());
        }
    }
};

template <typename F>
struct hpx::traits::get_task_bytes<hpx::compiler::inferred_function<F>>
{
    [[nodiscard]] static constexpr std::size_t call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_task_bytes<F>::call(f.f);
    }
};

template <typename F>
struct hpx::traits::get_task_bytes_factor<hpx::compiler::inferred_function<F>>
{
    [[nodiscard]] static constexpr float call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_task_bytes_factor<F>::call(f.f);
    }
};

// A wrapped builtin operation still costs what its bytes cost.
template <typename F>
struct hpx::traits::is_memory_bound_builtin_operation<
    hpx::compiler::inferred_function<F>> : is_memory_bound_builtin_operation<F>
{
};

// The wrapped function keeps its stack size.
template <typename F, hpx::threads::thread_stacksize Default>
struct hpx::traits::get_stack_size<hpx::compiler::inferred_function<F>, Default>
  : get_stack_size<F, Default>
{
    [[nodiscard]] static constexpr threads::thread_stacksize call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_stack_size<F, Default>::call(f.f);
    }
};

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
// The wrapped function keeps its address and annotation.
template <typename F>
struct hpx::traits::get_function_address<hpx::compiler::inferred_function<F>>
{
    static constexpr std::size_t call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_function_address<F>::call(f.f);
    }
};

template <typename F>
struct hpx::traits::get_function_annotation<hpx::compiler::inferred_function<F>>
{
    static constexpr char const* call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_function_annotation<F>::call(f.f);
    }
};

template <typename F>
struct hpx::traits::get_function_annotation_tracing<
    hpx::compiler::inferred_function<F>>
{
    static hpx::tracing::annotation_handle call(
        hpx::compiler::inferred_function<F> const& f) noexcept
    {
        return get_function_annotation_tracing<F>::call(f.f);
    }
};
#endif
