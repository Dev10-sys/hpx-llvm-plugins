//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// inferred_task with HPX: the estimates reach HPX's traits and the chunker,
// sizes and times given by the user win, and the wrapped function runs as the
// function itself. Built twice: with the plugin (HPX_TEST_WITH_PLUGIN) and
// without it, where all estimates are unknown and everything else holds.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/compiler/inferred_task.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <numeric>
#include <vector>

void opaque_update(double& x);

using hpx::compiler::inferred_task;
using hpx::threads::task_size;

namespace {

    using namespace std::chrono_literals;

#if defined(HPX_TEST_WITH_PLUGIN)
    constexpr bool with_plugin = true;
#else
    constexpr bool with_plugin = false;
#endif

    template <typename... Args, typename F>
    task_size size_for(F const& f)
    {
        return hpx::traits::get_task_size_for<F, Args...>::call(f);
    }

    // What the algorithms read before they run a loop body. An HPX that asks
    // with the types of the arguments needs to know the policy as well.
    template <typename... Args, typename F>
    hpx::threads::task_size_and_time call_of(F const& f)
    {
        namespace pd = hpx::parallel::detail;
        if constexpr (requires {
                          sizeof(hpx::traits::get_task_timing_for<F*, Args...>);
                      })
        {
            return pd::task_size_of_call<hpx::execution::parallel_policy,
                Args...>(f);
        }
        else
        {
            return pd::task_size_of_call<Args...>(f);
        }
    }

    template <typename F>
    hpx::chrono::picoseconds time_of(F const& f)
    {
        return hpx::traits::get_task_time<F>::call(f);
    }

    void estimates_reach_the_traits()
    {
        auto const scale = inferred_task([](double& x) { x = 2.0 * x + 1.0; });

        if constexpr (with_plugin)
        {
            HPX_TEST(size_for<double&>(scale) == task_size::nano);
            HPX_TEST(hpx::traits::get_task_size<decltype(scale)>::call(scale) ==
                task_size::nano);
            HPX_TEST_LT(0, time_of(scale).count());
            HPX_TEST_LT(time_of(scale), hpx::chrono::picoseconds(100ns));
        }
        else
        {
            HPX_TEST(size_for<double&>(scale) == task_size::unknown);
            HPX_TEST_EQ(time_of(scale).count(), 0);
        }

        hpx::threads::task_size_and_time const iteration =
            call_of<double&>(scale);
        HPX_TEST(iteration.size ==
            (with_plugin ? task_size::nano : task_size::unknown));
        HPX_TEST_EQ(iteration.time, time_of(scale));

        // what task_size_chunk_size takes for the time of an iteration
        hpx::execution::experimental::task_size_chunk_size const chunking;
        auto const measured = chunking.measure_iteration(
            hpx::execution::par.executor(), scale, std::size_t(1000));
        if constexpr (with_plugin)
        {
            HPX_TEST_EQ(measured.as_picoseconds(), time_of(scale));
        }
        else
        {
            HPX_TEST(!measured);
        }

        // what hpx::post stores in the hint of the thread
        auto const task = inferred_task([] { return 6 * 7; });
        hpx::threads::thread_schedule_hint hint;
        hpx::threads::detail::set_task_size(hint, task);
        HPX_TEST(hint.task_size() ==
            (with_plugin ? task_size::nano : task_size::unknown));
    }

    void what_the_compiler_cant_see_stays_unknown()
    {
        auto const opaque = inferred_task([](double& x) { opaque_update(x); });
        HPX_TEST(size_for<double&>(opaque) == task_size::unknown);
        HPX_TEST_EQ(time_of(opaque).count(), 0);

        auto const loop_n = inferred_task([](double* x, int n) {
            for (int i = 0; i < n; ++i)
                x[i] += 1.0;
        });
        HPX_TEST_EQ(time_of(loop_n).count(), 0);
    }

    void sizes_and_times_of_the_user_win()
    {
        auto body = [](double& x) { x = 2.0 * x + 1.0; };

        auto const large = inferred_task(hpx::large_task(body));
        HPX_TEST(size_for<double&>(large) == task_size::large);
        HPX_TEST(hpx::traits::get_task_size<decltype(large)>::call(large) ==
            task_size::large);
        HPX_TEST_EQ(time_of(large).count(), 0);

        auto const timed = inferred_task(hpx::timed_task(body, 5us));
        HPX_TEST_EQ(time_of(timed), hpx::chrono::picoseconds(5us));
        HPX_TEST(size_for<double&>(timed) == task_size::small_);

        // a default given by the caller applies only without an estimate
        auto const opaque = inferred_task([](double& x) { opaque_update(x); });
        HPX_TEST((hpx::traits::get_task_size<decltype(opaque),
                      task_size::medium>::call(opaque) == task_size::medium));
    }

    void generic_functions_and_projections()
    {
        auto const generic = inferred_task([](auto& x) { x *= 3; });

        // the algorithms give the types of the arguments: an estimate
        HPX_TEST(size_for<int&>(generic) ==
            (with_plugin ? task_size::nano : task_size::unknown));

        // without them there is no call operator to estimate
        HPX_TEST_EQ(time_of(generic).count(), 0);

        // an element passed through a projection has no type to call the
        // function with, which must not instantiate it
        HPX_TEST(size_for<hpx::parallel::detail::unknown_task_size_argument>(
                     generic) == task_size::unknown);
    }

    void library_operations_keep_their_sizes()
    {
        auto const plus = inferred_task(std::plus<>());
        HPX_TEST((size_for<int, int>(plus) == task_size::nano));
        HPX_TEST_EQ(time_of(plus).count(), 0);
        HPX_TEST(hpx::traits::is_memory_bound_builtin_operation<
            std::decay_t<decltype(plus)>>::value);
    }

    void stack_sizes_pass_through()
    {
        auto const stackless = inferred_task(hpx::no_stack([] {}));
        HPX_TEST(hpx::traits::get_stack_size<
                     std::decay_t<decltype(stackless)>>::call(stackless) ==
            hpx::threads::thread_stacksize::nostack);
    }

    void algorithms_run_the_function()
    {
        std::vector<double> v(10007);
        std::iota(v.begin(), v.end(), 0.0);

        hpx::for_each(hpx::execution::par, v.begin(), v.end(),
            inferred_task([](double& x) { x = 2.0 * x + 1.0; }));
        for (std::size_t i = 0; i != v.size(); ++i)
        {
            HPX_TEST_EQ(v[i], 2.0 * static_cast<double>(i) + 1.0);
        }

        auto const policy = hpx::execution::par.with(
            hpx::execution::experimental::task_size_chunk_size());
        double const sum =
            hpx::transform_reduce(policy, v.begin(), v.end(), 0.0,
                std::plus<>(), inferred_task([](double x) { return x / 2.0; }));
        double const expected = std::accumulate(v.begin(), v.end(), 0.0) / 2.0;
        HPX_TEST_EQ(sum, expected);

        std::size_t const odd = hpx::count_if(policy, v.begin(), v.end(),
            inferred_task(
                [](double x) { return static_cast<long long>(x) % 2 == 1; }));
        HPX_TEST_EQ(odd, v.size());
    }

    int hpx_main()
    {
        estimates_reach_the_traits();
        what_the_compiler_cant_see_stays_unknown();
        sizes_and_times_of_the_user_win();
        generic_functions_and_projections();
        library_operations_keep_their_sizes();
        stack_sizes_pass_through();
        algorithms_run_the_function();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
