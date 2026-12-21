//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The answers of the plugin without inferred_task. Built with the plugin and
// HPX_COMPILER_ANNOTATIONS against an HPX that asks the compiler itself, the
// functions HPX runs without a size or a time get the plugin's estimate,
// generic ones included, and, if that HPX asks for stack sizes as well
// (HPX_TEST_STACK_SIZES), the ones the plugin proves never to suspend no
// stack. Sizes, times and stack sizes given by the user win, and
// inferred_task works in the same program.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/mutex.hpp>
#include <hpx/thread.hpp>

#include <hpx/compiler/inferred_task.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <numeric>
#include <type_traits>
#include <vector>

void opaque_update(double& x);

using hpx::threads::task_size;

namespace {

    using namespace std::chrono_literals;
    namespace pd = hpx::parallel::detail;

    void functions_are_estimated()
    {
        auto const scale = [](double& x) { x = 2.0 * x + 1.0; };
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<double&>(scale);
        HPX_TEST(call.size == task_size::nano);
        HPX_TEST_LT(0, call.time.count());
        HPX_TEST_LT(call.time, hpx::chrono::picoseconds(100ns));

        // a generic function, for the types the algorithm calls it with
        auto const generic = [](auto& x) { x = 2.0 * x + 1.0; };
        hpx::threads::task_size_and_time const generic_call =
            pd::task_size_of_call<double&>(generic);
        HPX_TEST(generic_call.size == task_size::nano);
        HPX_TEST_LT(0, generic_call.time.count());

        // what the chunker reads for the function of a loop
        auto const sized = hpx::threads::detail::with_task_size_of(
            [] {}, [](double& x) { x = 2.0 * x + 1.0; });
        HPX_TEST_LT(0,
            hpx::traits::get_task_time<decltype(sized)>::call(sized).count());

        // what for_loop gives its partitioner for a body that indexes
        // memory with the loop variable
        std::vector<double> data(8, 1.0);
        auto const iterations = hpx::parallel::detail::make_part_iterations<
            hpx::execution::parallel_policy, std::size_t>(
            [&data](std::size_t i) { data[i] = 2.0 * data[i] + 1.0; });
        HPX_TEST_LT(0,
            hpx::traits::get_task_time<
                std::decay_t<decltype(iterations)>>::call(iterations)
                .count());

        // what hpx::post stores in the hint of the thread
        hpx::threads::thread_schedule_hint hint;
        hpx::threads::detail::set_task_size(hint, [] { return 6 * 7; });
        HPX_TEST(hint.task_size() == task_size::nano);
    }

    void what_the_compiler_cant_see_stays_unknown()
    {
        auto const opaque = [](double& x) { opaque_update(x); };
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<double&>(opaque);
        HPX_TEST(call.size == task_size::unknown);
        HPX_TEST_EQ(call.time.count(), 0);

        auto const loop_n = [](double* x, int n) {
            for (int i = 0; i < n; ++i)
                x[i] += 1.0;
        };
        hpx::threads::task_size_and_time const loop_call =
            pd::task_size_of_call<double*, int>(loop_n);
        HPX_TEST_EQ(loop_call.time.count(), 0);
    }

    void sizes_and_times_of_the_user_win()
    {
        auto body = [](double& x) { x = 2.0 * x + 1.0; };

        hpx::threads::task_size_and_time const large =
            pd::task_size_of_call<double&>(hpx::large_task(body));
        HPX_TEST(large.size == task_size::large);
        HPX_TEST_EQ(large.time.count(), 0);

        HPX_TEST_EQ(
            pd::task_size_of_call<double&>(hpx::timed_task(body, 5us)).time,
            hpx::chrono::picoseconds(5us));

        // the library's operations keep the sizes HPX gives them
        hpx::threads::task_size_and_time const plus =
            pd::task_size_of_call<double, double>(std::plus<>());
        HPX_TEST(plus.size == task_size::nano);
        HPX_TEST_EQ(plus.time.count(), 0);
    }

#if defined(HPX_TEST_STACK_SIZES)
    void stack_sizes()
    {
        using hpx::threads::thread_stacksize;

        // proven never to suspend: no stack instead of the default one
        thread_stacksize stack_size = thread_stacksize::default_;
        hpx::threads::detail::set_stack_size(stack_size, [] { return 6 * 7; });
        HPX_TEST(stack_size == thread_stacksize::nostack);

        // a call the compiler can't see may suspend
        double x = 1.0;
        stack_size = thread_stacksize::default_;
        hpx::threads::detail::set_stack_size(
            stack_size, [&x] { opaque_update(x); });
        HPX_TEST(stack_size == thread_stacksize::default_);

        // a stack size of the user wins
        stack_size = thread_stacksize::default_;
        hpx::threads::detail::set_stack_size(
            stack_size, hpx::threads::large_stack([] { return 6 * 7; }));
        HPX_TEST(stack_size == thread_stacksize::large);

        // the arguments hpx::async binds (deferred_call)
        stack_size = thread_stacksize::default_;
        hpx::threads::detail::set_stack_size(stack_size,
            hpx::util::deferred_call([](int i) { return 6 * i; }, 7));
        HPX_TEST(stack_size == thread_stacksize::nostack);
    }

    // functions that suspend through HPX keep the default stack
    void suspending_functions_keep_their_stack()
    {
        using hpx::threads::thread_stacksize;

        auto const stack_size_of = [](auto const& f) {
            thread_stacksize stack_size = thread_stacksize::default_;
            hpx::threads::detail::set_stack_size(stack_size, f);
            return stack_size;
        };

        HPX_TEST(stack_size_of([] { hpx::this_thread::yield(); }) ==
            thread_stacksize::default_);

        hpx::mutex m;
        HPX_TEST(stack_size_of([&m] { std::lock_guard<hpx::mutex> lock(m); }) ==
            thread_stacksize::default_);

        hpx::shared_future<int> const ready = hpx::make_ready_future(42);
        HPX_TEST(stack_size_of([ready] { return ready.get(); }) ==
            thread_stacksize::default_);

        hpx::latch done(1);
        HPX_TEST(stack_size_of([&done] { done.arrive_and_wait(); }) ==
            thread_stacksize::default_);
    }

    // a thread without a stack runs a function proven never to suspend
    void threads_without_a_stack_run()
    {
        using hpx::threads::thread_stacksize;

        std::atomic<int> result(0);
        auto const f = [&result] {
            result.store(42, std::memory_order_release);
        };
        thread_stacksize stack_size = thread_stacksize::default_;
        hpx::threads::detail::set_stack_size(stack_size, f);
        HPX_TEST(stack_size == thread_stacksize::nostack);

        hpx::post(hpx::execution::experimental::with_stacksize(
                      hpx::execution::parallel_executor(), stack_size),
            f);
        while (result.load(std::memory_order_acquire) != 42)
        {
            hpx::this_thread::yield();
        }
        HPX_TEST_EQ(result.load(), 42);
    }
#endif

    void inferred_task_still_works()
    {
        auto const scale =
            hpx::compiler::inferred_task([](double& x) { x = 2.0 * x + 1.0; });
        HPX_TEST_LT(0,
            hpx::traits::get_task_time<decltype(scale)>::call(scale).count());
    }

    void algorithms_run_the_function()
    {
        std::vector<double> v(10007);
        std::iota(v.begin(), v.end(), 0.0);

        auto const policy = hpx::execution::par.with(
            hpx::execution::experimental::task_size_chunk_size());
        hpx::for_each(
            policy, v.begin(), v.end(), [](double& x) { x = 2.0 * x + 1.0; });
        hpx::for_each(policy, v.begin(), v.end(), [](auto& x) { x -= 1.0; });
        for (std::size_t i = 0; i != v.size(); ++i)
        {
            HPX_TEST_EQ(v[i], 2.0 * static_cast<double>(i));
        }

        double const sum = hpx::transform_reduce(policy, v.begin(), v.end(),
            0.0, std::plus<>(), [](double x) { return x / 2.0; });
        HPX_TEST_EQ(sum, std::accumulate(v.begin(), v.end(), 0.0) / 2.0);
    }

    int hpx_main()
    {
        functions_are_estimated();
        what_the_compiler_cant_see_stays_unknown();
        sizes_and_times_of_the_user_win();
#if defined(HPX_TEST_STACK_SIZES)
        stack_sizes();
        suspending_functions_keep_their_stack();
        threads_without_a_stack_run();
#endif
        inferred_task_still_works();
        algorithms_run_the_function();
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
