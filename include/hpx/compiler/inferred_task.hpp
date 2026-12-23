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
/// An HPX that asks the compiler itself (compiled with
/// HPX_COMPILER_ANNOTATIONS, which the CMake target HPXLLVMPlugins::task_size
/// defines) estimates the functions it runs without the wrapper. The wrapper
/// is for an HPX that doesn't, and it works with both.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>

#include <cstddef>
#include <cstdint>
#include <type_traits>

#if defined(__clang__) && !defined(_MSC_VER) &&                                \
    !defined(HPX_COMPILER_NO_TASK_TIME_QUERIES)
#define HPX_COMPILER_HAVE_TASK_TIME_QUERIES
#endif

// The query the plugin replaces: the run time of one call of the given probe
// in picoseconds, 0 if there is no estimate. This definition is what runs if
// the plugin is not loaded. It is weak so that the optimizer can't look into
// it and fold the calls to 0 before the plugin gets to see them. An HPX that
// queries the compiler itself (HPX_COMPILER_ANNOTATIONS) defines it already.
#if defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES) &&                            \
    !defined(HPX_HAVE_COMPILER_ANNOTATIONS)
extern "C" __attribute__((weak)) std::int64_t hpx_task_time_ps_v1(
    void (*)()) noexcept
{
    return 0;
}
#endif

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

    // The function the plugin estimates: one call of f with arguments of the
    // types Args. It returns the result, so that the optimizer keeps the work
    // that produces it. It is never called.
    template <typename F, typename... Args>
    decltype(auto) task_time_probe(F f, Args... args)
    {
        return HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Args, args)...);
    }

    template <typename T>
    inline constexpr bool is_unknown_argument_v =
        std::is_same_v<std::remove_cvref_t<T>,
            hpx::parallel::detail::unknown_task_size_argument>;

    // The estimated run time of a call of f with arguments of the types
    // Args, 0 if there is none. An argument passed through a projection has
    // no known type and is not used to instantiate f: a generic f would fail
    // to compile with it.
    template <typename F, typename... Args>
    [[nodiscard]] std::int64_t estimated_time_for() noexcept
    {
#if defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES)
        if constexpr ((is_unknown_argument_v<Args> || ...))
        {
            return 0;
        }
        else if constexpr (std::is_invocable_v<F&, Args...>)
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
        {
            return 0;
        }
#else
        return 0;
#endif
    }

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
        if constexpr (hpx::compiler::detail::is_library_operation_v<F>)
        {
            return threads::task_size::unknown;
        }
        else
        {
            return hpx::compiler::detail::size_of_time(
                hpx::compiler::detail::estimated_time_for<F, Args...>());
        }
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
