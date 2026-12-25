//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The estimates of the plugin without inferred_task. Built with the plugin and
// hpx/compiler/task_timing.hpp, which the compiler includes, against an HPX
// that asks for the timing with the types of the arguments. The functions given
// to the parallel algorithms without a size or a time then get the plugin's
// estimate, generic ones included. Sizes and times given by the user win, and
// inferred_task works in the same program.
#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/compiler/inferred_task.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <numeric>
#include <type_traits>
#include <vector>

void opaque_update(double& x);

using hpx::threads::task_size;

namespace {

    using namespace std::chrono_literals;
    namespace pd = hpx::parallel::detail;
    using par = hpx::execution::parallel_policy;

    void functions_are_estimated()
    {
        auto const scale = [](double& x) { x = 2.0 * x + 1.0; };
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<par, double&>(scale);
        HPX_TEST(call.size == task_size::nano);
        HPX_TEST_LT(0, call.time.count());
        HPX_TEST_LT(call.time, hpx::chrono::picoseconds(100ns));

        // a generic function, for the types the algorithm calls it with
        auto const generic = [](auto& x) { x = 2.0 * x + 1.0; };
        hpx::threads::task_size_and_time const generic_call =
            pd::task_size_of_call<par, double&>(generic);
        HPX_TEST(generic_call.size == task_size::nano);
        HPX_TEST_LT(0, generic_call.time.count());

        // the chunker isn't told a time for a function that runs a chunk
        auto const sized = hpx::threads::detail::with_task_size_of(
            [] {}, [](double* x, std::size_t) { *x = 2.0 * *x + 1.0; });
        HPX_TEST_EQ(
            hpx::traits::get_task_time<decltype(sized)>::call(sized).count(),
            0);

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
    }

    // The vectorizing policies call the function with vector packs, and an
    // element passed through a projection has another type
    void functions_called_with_other_types_are_not_estimated()
    {
        auto const generic = [](auto& x) { x = 2.0 * x + 1.0; };
        HPX_TEST_EQ(
            (pd::task_size_of_call<par, pd::unknown_task_size_argument>(generic)
                    .time.count()),
            0);
#if defined(HPX_HAVE_DATAPAR)
        HPX_TEST_EQ(
            (pd::task_size_of_call<hpx::execution::par_simd_policy, double&>(
                generic)
                    .time.count()),
            0);
#endif
    }

    // HPX's wrappers have the estimate of the function inside
    void wrappers_are_estimated()
    {
        auto const generic = [](auto& x) { x = 2.0 * x + 1.0; };
        HPX_TEST_LT(0,
            (pd::task_size_of_call<par, double&>(
                hpx::annotated_function(generic, "generic"))
                    .time.count()));
        HPX_TEST_LT(0,
            (pd::task_size_of_call<par, double&>(
                hpx::bind_back(
                    [](auto& x, double const y) { x = 2.0 * x + y; }, 1.0))
                    .time.count()));
    }

    void what_the_compiler_cant_see_stays_unknown()
    {
        auto const opaque = [](double& x) { opaque_update(x); };
        hpx::threads::task_size_and_time const call =
            pd::task_size_of_call<par, double&>(opaque);
        HPX_TEST(call.size == task_size::unknown);
        HPX_TEST_EQ(call.time.count(), 0);

        auto const loop_n = [](double* x, int n) {
            for (int i = 0; i < n; ++i)
                x[i] += 1.0;
        };
        hpx::threads::task_size_and_time const loop_call =
            pd::task_size_of_call<par, double*, int>(loop_n);
        HPX_TEST_EQ(loop_call.time.count(), 0);
    }

    void sizes_and_times_of_the_user_win()
    {
        auto body = [](double& x) { x = 2.0 * x + 1.0; };

        hpx::threads::task_size_and_time const large =
            pd::task_size_of_call<par, double&>(hpx::large_task(body));
        HPX_TEST(large.size == task_size::large);
        HPX_TEST_EQ(large.time.count(), 0);

        hpx::threads::task_size_and_time const timed =
            pd::task_size_of_call<par, double&>(hpx::timed_task(body, 5us));
        HPX_TEST_EQ(timed.time.count(), hpx::chrono::picoseconds(5us).count());

        // the library's operations keep the sizes HPX gives them
        hpx::threads::task_size_and_time const plus =
            pd::task_size_of_call<par, double, double>(std::plus<>());
        HPX_TEST(plus.size == task_size::nano);
        HPX_TEST_EQ(plus.time.count(), 0);
    }

    void inferred_task_still_works()
    {
        auto const scale =
            hpx::compiler::inferred_task([](double& x) { x = 2.0 * x + 1.0; });
        HPX_TEST_LT(0,
            hpx::traits::get_task_time<decltype(scale)>::call(scale).count());

        auto const generic =
            hpx::compiler::inferred_task([](auto& x) { x = 2.0 * x + 1.0; });
        HPX_TEST_LT(
            0, (pd::task_size_of_call<par, double&>(generic).time.count()));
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
        functions_called_with_other_types_are_not_estimated();
        wrappers_are_estimated();
        what_the_compiler_cant_see_stays_unknown();
        sizes_and_times_of_the_user_win();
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
