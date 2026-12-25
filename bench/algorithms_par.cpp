//  Copyright (c) 2026 Dev10-sys
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How long HPX's algorithms take with hpx::execution::par, as a program calls
// them that knows nothing about task sizes. The program is built twice:
//
//   algorithms_par         without the plugin
//   algorithms_par_plugin  with the plugin and task_timing.hpp
//
// It prints the median time in microseconds for each algorithm and length.
// Without the plugin it also prints the time with the bytes of an iteration
// given by hand, for the bodies that do little more than move their data: what
// HPX would do if it knew the bytes of a call.
//
// The times of a laptop vary, so run both programs in turn several times, for
// instance with --hpx:threads=4.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <vector>

namespace {

#if defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES)
    constexpr char const* variant = "plugin";
#else
    constexpr char const* variant = "par";
#endif

    volatile double sink = 0.0;

    // The median of the times of run, for about 40 ms but at least 15 runs
    template <typename Run>
    double median_us(Run&& run)
    {
        using clock = std::chrono::steady_clock;
        using us = std::chrono::duration<double, std::micro>;

        for (int i = 0; i != 5; ++i)
        {
            run();
        }

        std::vector<double> times;
        auto const begin = clock::now();
        while (times.size() < 15 ||
            (us(clock::now() - begin).count() < 40000.0 && times.size() < 4000))
        {
            auto const start = clock::now();
            run();
            times.push_back(us(clock::now() - start).count());
        }
        auto const middle =
            times.begin() + static_cast<std::ptrdiff_t>(times.size() / 2);
        std::nth_element(times.begin(), middle, times.end());
        return *middle;
    }

    template <typename Run>
    void report(
        char const* name, std::size_t const n, char const* how, Run&& run)
    {
        std::printf("%s,%zu,%s,%.2f\n", name, n, how, median_us(run));
        std::fflush(stdout);
    }

    // The loop with the body as it is and, without the plugin, with the bytes
    // an iteration reads and writes
    template <typename Body, typename Loop>
    void compare(char const* name, std::size_t const n, std::size_t const bytes,
        Body const& body, Loop&& loop)
    {
        report(name, n, variant, [&] { loop(body); });
#if !defined(HPX_COMPILER_HAVE_TASK_TIME_QUERIES)
        if (bytes != 0)
        {
            auto const sized = hpx::threads::detail::with_task_size(
                body, hpx::parallel::util::detail::memory_task_size(bytes));
            report(name, n, "bytes", [&] { loop(sized); });
        }
#endif
    }

    void run(std::size_t const n)
    {
        auto const& par = hpx::execution::par;

        std::vector<double> a(n), b(n, 1.0), c(n, 0.0);
        for (std::size_t i = 0; i != n; ++i)
        {
            a[i] = static_cast<double>((i * 7919) % 1000) * 1e-3;
        }

        compare(
            "for_each 0.5x+1", n, 16, [](double& x) { x = 0.5 * x + 1.0; },
            [&](auto const& f) { hpx::for_each(par, b.begin(), b.end(), f); });

        compare(
            "for_each sin", n, 0, [](double& x) { x = std::sin(x) + 1.0; },
            [&](auto const& f) { hpx::for_each(par, b.begin(), b.end(), f); });

        compare(
            "transform a+3b", n, 24,
            [](double x, double y) { return x + 3.0 * y; },
            [&](auto const& f) {
                hpx::transform(
                    par, a.begin(), a.end(), b.begin(), c.begin(), f);
            });

        double const* in = a.data();
        double* out = c.data();
        compare(
            "for_loop stencil", n, 16,
            [in, out](std::size_t const i) {
                out[i] = in[i] + 0.25 * (in[i - 1] - 2.0 * in[i] + in[i + 1]);
            },
            [&](auto const& f) {
                hpx::experimental::for_loop(par, std::size_t(1), n - 1, f);
            });

        compare(
            "reduce max", n, 8,
            [](double x, double y) { return x < y ? y : x; },
            [&](auto const& f) {
                sink = hpx::reduce(par, a.begin(), a.end(), 0.0, f);
            });

        compare(
            "count_if", n, 8, [](double x) { return x > 0.5; },
            [&](auto const& f) {
                sink = static_cast<double>(
                    hpx::count_if(par, a.begin(), a.end(), f));
            });

        compare(
            "transform_reduce", n, 8, [](double x) { return x * x; },
            [&](auto const& f) {
                sink = hpx::transform_reduce(
                    par, a.begin(), a.end(), 0.0, std::plus<>(), f);
            });
    }

    int hpx_main()
    {
        for (std::size_t const n : {1000, 10000, 100000, 1000000})
        {
            run(n);
        }
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
